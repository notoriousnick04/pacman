// Host ASan harness: real web server + real download worker + real queue,
// with fake HTTP. Exercises the full shared pipeline for memory errors.
// Run manually:
//   g++ -std=c++17 -g -O1 -fsanitize=address -D_PACMAN_HOST_UNUSED \
//       -DPACMAN_HOST -I src -I tests -I third_party/cjson tests/host_queue_check.cpp \
//       src/core/*.cpp third_party/cjson/cJSON.c src/platform/ps4/ps4_server.cpp \
//       src/platform/ps4/ps4_worker.cpp -o /tmp/queue_check && /tmp/queue_check
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "core/download_queue.hpp"
#include "core/http.hpp"
#include "core/web_form.hpp"
#include "platform/ps4/ps4_server.hpp"
#include "platform/ps4/ps4_worker.hpp"

const char* g_alloc_phase = "host";

namespace {

const char* kCreate = R"({"success":true,"error":null,"detail":"","data":{"webdownload_id":77}})";
const char* kMylist = R"({"success":true,"error":null,"data":[
  {"id":77,"name":"game.pkg","download_state":"completed","download_finished":true,
   "files":[{"id":5,"name":"game.pkg","size":4096},
            {"id":6,"name":"dlc.pkg","size":2048}]}]})";
const char* kRequestdl = R"({"success":true,"error":null,"data":"https://cdn.example/x?token=1"})";

}  // namespace

int main() {
  DownloadQueue queue("/tmp/pacman-qcheck/pkg", "/tmp/pacman-qcheck/dl");
  queue.prepare_directories();

  HttpRequestFn request = [](const std::string& url,
                             const HttpRequestOptions&) -> HttpResult {
    if (url.find("createwebdownload") != std::string::npos) return {200, kCreate, ""};
    if (url.find("mylist") != std::string::npos) return {200, kMylist, ""};
    if (url.find("requestdl") != std::string::npos) return {200, kRequestdl, ""};
    return {404, "", "not found"};
  };

  HttpDownloadFn download = [](const std::string&, const std::string& dest_path,
                               const DownloadProgressFn& progress,
                               const CancelFn& cancel) -> HttpDownloadResult {
    FILE* f = std::fopen(dest_path.c_str(), "wb");
    if (!f) return {false, "cannot open"};
    const std::vector<char> block(8192, 'x');
    for (int i = 0; i < 64; ++i) {
      if (cancel && cancel()) {
        std::fclose(f);
        return {false, "cancelled"};
      }
      std::fwrite(block.data(), 1, block.size(), f);
      if (progress) progress(static_cast<unsigned long>((i + 1) * block.size()), 64 * 8192);
    }
    std::fclose(f);
    return {true, ""};
  };

  start_worker(queue, request, download);

  WebSetupHandlers handlers;
  handlers.set_key = [](const std::string&) {};
  handlers.submit_links = [&queue](const std::string& links, const std::string& password) {
    queue.submit(links, "key", password);
  };
  handlers.set_password = [&queue](int id, const std::string& pw) { queue.set_password(id, pw); };
  handlers.key_set = [] { return true; };
  handlers.queue_rows_html = [&queue] {
    std::string rows;
    for (const DownloadJob& job : queue.snapshot()) {
      std::string state = job_state_name(job.state);
      if (!job.error.empty()) state += " - " + job.error;
      rows += "<tr><td>" + html_escape(job.display_name) + "</td><td>" + html_escape(state) +
              "</td></tr>";
    }
    return rows;
  };

  std::string error;
  if (!start_web_server(18080, "tok12345", "1234", handlers, error)) {
    std::printf("server failed: %s\n", error.c_str());
  }

  for (int round = 0; round < 300; ++round) {
    queue.submit("https://akirabox.to/link" + std::to_string(round) + "/file", "key");
    handlers.queue_rows_html();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }

  stop_worker();
  stop_web_server();
  std::printf("queue check done, no ASan errors\n");
  return 0;
}
