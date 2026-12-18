#include "platform/ps4/ps4_worker.hpp"

#include <time.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>

#include "core/log.hpp"
#include "core/speed_meter.hpp"
#include "core/torbox.hpp"
#include "core/web_form.hpp"

extern const char* g_alloc_phase;

namespace {

std::thread g_worker_thread;
DownloadQueue* g_queue = nullptr;
HttpRequestFn g_request;
HttpDownloadFn g_download;

constexpr int kPollSeconds = 3;
constexpr int kPollAttempts = 300;  // ~15 minutes (TorBox may fetch the file first)

uint32_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(ts.tv_sec) * 1000u + static_cast<uint32_t>(ts.tv_nsec / 1000000);
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

void set_failed(DownloadQueue& queue, int id, const std::string& message) {
  queue.update(id, [&](DownloadJob& j) {
    j.state = JobState::Failed;
    j.error = message;
  });
  app_log("worker: job %d failed: %s", id, message.c_str());
}

bool transfer(DownloadQueue& queue, int id, const std::string& url, const std::string& dest,
              unsigned long offset, SpeedMeter& meter) {
  g_alloc_phase = "worker-transfer";
  const std::string part = dest + ".part";
  auto attempt = [&]() {
    return g_download(
        url, part,
        [&](unsigned long done, unsigned long total) {
          speed_meter_update(meter, done, now_ms());
          const unsigned long speed = meter.speed_bps;
          queue.update(id, [&](DownloadJob& j) {
            j.state = JobState::Downloading;
            j.done_bytes = offset + done;
            if (total > 0) j.total_bytes = total;
            j.speed_bps = speed;
          });
        },
        [&] { return queue.cancelled(); });
  };

  HttpDownloadResult res = attempt();
  // An expired or Range-hostile link cannot resume: restart once from zero.
  if (!res.ok && res.error == "server does not support resume" && !queue.cancelled()) {
    app_log("worker: resume refused, restarting %s from scratch", dest.c_str());
    queue.update(id, [](DownloadJob& j) {
      j.error = "restarted from 0 (server refused to resume)";
    });
    std::remove(part.c_str());
    res = attempt();
  }

  if (!res.ok) {
    std::remove(part.c_str());
    set_failed(queue, id, explain_job_error(res.error));
    return false;
  }
  if (std::rename(part.c_str(), dest.c_str()) != 0) {
    std::remove(part.c_str());
    set_failed(queue, id, "could not rename the finished file");
    return false;
  }
  return true;
}

void process_job(DownloadQueue& queue, DownloadJob job) {
  const std::string lower_url = lower(job.source_url);
  if (lower_url.rfind("magnet:", 0) == 0 ||
      (lower_url.size() > 8 && lower_url.compare(lower_url.size() - 8, 8, ".torrent") == 0)) {
    set_failed(queue, job.id, "torrents are not supported yet");
    return;
  }

  SpeedMeter meter;
  const bool direct =
      is_package_filename(filename_from_url(job.source_url)) || job.torbox_key.empty();
  if (direct) {
    app_log("worker: direct download %s -> %s", job.source_url.c_str(), job.save_path.c_str());
    if (transfer(queue, job.id, job.source_url, job.save_path, 0, meter)) {
      queue.update(job.id, [](DownloadJob& j) { j.state = JobState::Done; });
    }
    return;
  }

  // TorBox web download: create, wait until ready, then fetch each file.
  HttpRequestOptions create_opts;
  create_opts.method = "POST";
  create_opts.headers = {{"Authorization", "Bearer " + job.torbox_key},
                         {"Content-Type", "application/x-www-form-urlencoded"}};
  create_opts.body = torbox_create_body(job.source_url, job.password);
  g_alloc_phase = "worker-torbox";
  HttpResult res = g_request(std::string(torbox_base()) + "/webdl/createwebdownload", create_opts);
  if (!res.ok()) {
    set_failed(queue, job.id,
               "TorBox: " + (res.error.empty() ? "HTTP " + std::to_string(res.status) : res.error));
    return;
  }
  long web_id = 0;
  std::string error;
  if (!torbox_parse_create(res.body, web_id, error)) {
    std::string lowered = lower(error);
    if (lowered.find("password") != std::string::npos) {
      queue.update(job.id, [&](DownloadJob& j) {
        j.state = JobState::PasswordRequired;
        j.error = "TorBox: " + error;
      });
    } else {
      set_failed(queue, job.id, "TorBox: " + error);
    }
    return;
  }
  app_log("worker: TorBox item %ld created for %s", web_id, job.source_url.c_str());

  TorBoxList list;
  bool ready = false;
  std::string last_poll_error;
  for (int attempt = 0; attempt < kPollAttempts; ++attempt) {
    if (queue.cancelled()) {
      set_failed(queue, job.id, "cancelled");
      return;
    }
    g_alloc_phase = "worker-poll";
    HttpRequestOptions list_opts;
    list_opts.headers = {{"Authorization", "Bearer " + job.torbox_key}};
    HttpResult list_res =
        g_request(std::string(torbox_base()) + "/webdl/mylist?id=" + std::to_string(web_id),
                  list_opts);
    if (list_res.ok()) {
      if (torbox_parse_mylist(list_res.body, web_id, list, error) && torbox_files_ready(list)) {
        ready = true;
        break;
      }
      last_poll_error = error;
      const std::string state_text = list.state.empty() ? error : list.state;
      queue.update(job.id, [&](DownloadJob& j) {
        j.note = "torbox: " + state_text;
        if (list.total_size > 0) j.total_bytes = list.total_size;
      });
      if (attempt % 10 == 0) {
        app_log("worker: item %ld not ready yet (state=%s)", web_id, state_text.c_str());
      }
    } else {
      last_poll_error = list_res.error.empty() ? "HTTP " + std::to_string(list_res.status)
                                              : list_res.error;
      if (list_res.status == 401 || list_res.status == 403) {
        set_failed(queue, job.id, "TorBox: " + last_poll_error);
        return;
      }
    }
    if (attempt == 0) app_log("worker: waiting for TorBox to prepare item %ld", web_id);
    usleep(kPollSeconds * 1000 * 1000);
  }
  if (!ready) {
    set_failed(queue, job.id,
               "TorBox: timed out waiting for the download" +
                   (last_poll_error.empty() ? "" : " (" + last_poll_error + ")"));
    return;
  }

  app_log("worker: item %ld ready (state=%s finished=%d present=%d files=%u)", web_id,
          list.state.c_str(), list.finished ? 1 : 0, list.present ? 1 : 0,
          static_cast<unsigned>(list.files.size()));
  queue.update(job.id, [&](DownloadJob& j) {
    j.total_bytes = list.total_size;
    j.done_bytes = 0;
    j.state = JobState::Downloading;
    if (!list.files.empty()) j.display_name = sanitize_filename(list.files[0].name);
  });

  unsigned long offset = 0;
  for (const TorBoxFile& file : list.files) {
    if (queue.cancelled()) {
      set_failed(queue, job.id, "cancelled");
      return;
    }
    // requestdl takes the token as a query parameter (per the API docs); the
    // file may also take a moment to become available, so retry briefly.
    const std::string requestdl_url = std::string(torbox_base()) + "/webdl/requestdl?token=" +
                                      urlencode(job.torbox_key) + "&web_id=" +
                                      std::to_string(web_id) + "&file_id=" +
                                      std::to_string(file.id);
    std::string url;
    bool got_link = false;
    for (int attempt = 0; attempt < 5 && !got_link; ++attempt) {
      if (attempt > 0) usleep(2 * 1000 * 1000);
      if (queue.cancelled()) {
        set_failed(queue, job.id, "cancelled");
        return;
      }
      HttpRequestOptions dl_opts;
      dl_opts.headers = {{"Authorization", "Bearer " + job.torbox_key}};
      HttpResult dl_res = g_request(requestdl_url, dl_opts);
      app_log("worker: requestdl attempt %d -> status=%ld err=%s body=%.160s", attempt + 1,
              dl_res.status, dl_res.error.c_str(), dl_res.body.c_str());
      if (dl_res.ok() && torbox_parse_requestdl(dl_res.body, url, error)) got_link = true;
    }
    if (!got_link) {
      set_failed(queue, job.id, "TorBox: " + (error.empty() ? "could not get a link" : error));
      return;
    }

    // Remote-supplied name: reduce it to a safe basename, and route by the
    // final extension so TorBox-delivered .pkg files stay install-ready.
    const std::string name = sanitize_filename(file.name.empty() ? "torbox-file" : file.name);
    const std::string dir = destination_dir(name, queue.pkg_dir(), queue.downloads_dir());
    const std::string dest = unique_path(
        dir, name, [](const std::string& p) {
          return std::filesystem::exists(p) || std::filesystem::exists(p + ".part");
        });
    app_log("worker: file %s -> %s", file.name.c_str(), dest.c_str());
    if (!transfer(queue, job.id, url, dest, offset, meter)) return;
    offset += file.size;
  }

  queue.update(job.id, [](DownloadJob& j) { j.state = JobState::Done; });
}

void worker_loop() {
  app_log("worker: started");
  while (!g_queue->cancelled()) {
    DownloadJob job;
    g_alloc_phase = "worker-idle";
    if (!g_queue->next_queued(job)) {
      usleep(200 * 1000);
      continue;
    }
    app_log("worker: job %d %s", job.id, job.display_name.c_str());
    g_alloc_phase = "worker-job";
    process_job(*g_queue, job);
  }
  app_log("worker: stopped");
}

}  // namespace

bool start_worker(DownloadQueue& queue, HttpRequestFn request, HttpDownloadFn download) {
  if (g_worker_thread.joinable()) return true;
  g_queue = &queue;
  g_request = std::move(request);
  g_download = std::move(download);
  g_worker_thread = std::thread(worker_loop);
  return true;
}

void stop_worker() {
  if (g_queue) g_queue->cancel();
  if (g_worker_thread.joinable()) g_worker_thread.join();
  app_log("worker: joined");
}
