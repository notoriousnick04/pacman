#include "core/download_queue.hpp"

#include <cctype>
#include <filesystem>
#include <fstream>

#include "cJSON.h"

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string percent_decode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const int hi = i + 2 < s.size() ? hex_value(s[i + 1]) : -1;
    const int lo = i + 2 < s.size() ? hex_value(s[i + 2]) : -1;
    if (s[i] == '%' && hi >= 0 && lo >= 0) {
      out += static_cast<char>(hi * 16 + lo);
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

}  // namespace

const char* job_state_name(JobState state) {
  switch (state) {
    case JobState::Queued: return "QUEUED";
    case JobState::Resolving: return "RESOLVING";
    case JobState::Downloading: return "DOWNLOADING";
    case JobState::PasswordRequired: return "PASSWORD?";
    case JobState::Done: return "DONE";
    case JobState::Failed: return "FAILED";
  }
  return "?";
}

std::string sanitize_filename(const std::string& raw) {
  const size_t slash = raw.find_last_of("/\\");
  const std::string base = slash == std::string::npos ? raw : raw.substr(slash + 1);

  std::string name;
  for (char c : base) {
    const bool safe = std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' ||
                      c == '-' || c == ' ';
    name += safe ? c : '_';
  }
  if (name.empty() || name == "." || name == "..") return "download.bin";
  return name;
}

std::string filename_from_url(const std::string& url) {
  std::string path = url;
  const size_t query = path.find_first_of("?#");
  if (query != std::string::npos) path = path.substr(0, query);
  const size_t slash = path.find_last_of('/');
  const std::string segment =
      percent_decode(slash == std::string::npos ? path : path.substr(slash + 1));
  return sanitize_filename(segment);
}

std::string destination_dir(const std::string& name, const std::string& pkg_dir,
                            const std::string& downloads_dir) {
  return is_package_filename(name) ? pkg_dir : downloads_dir;
}

bool is_package_filename(const std::string& name) {
  const std::string l = lower(name);
  return l.size() > 4 && l.compare(l.size() - 4, 4, ".pkg") == 0;
}

std::string explain_job_error(const std::string& raw) {
  if (raw.empty()) return "";
  const std::string lower_raw = lower(raw);
  const bool http_auth = raw.rfind("HTTP 401", 0) == 0 || raw.rfind("HTTP 403", 0) == 0;
  if (http_auth || lower_raw.find("password") != std::string::npos) {
    return raw + " - PASSWORD MAY BE REQUIRED, RESUBMIT WITH A PASSWORD";
  }
  return raw;
}

std::string unique_path(const std::string& dir, const std::string& name,
                        const std::function<bool(const std::string&)>& exists) {
  const std::string prefix = dir.empty() ? "" : dir + "/";
  std::string candidate = prefix + name;
  const size_t dot = name.find_last_of('.');
  const std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
  const std::string ext = dot == std::string::npos ? "" : name.substr(dot);
  for (int n = 1; exists(candidate); ++n) {
    candidate = prefix + stem + " (" + std::to_string(n) + ")" + ext;
  }
  return candidate;
}

DownloadQueue::DownloadQueue(std::string pkg_dir, std::string downloads_dir,
                             std::string state_path)
    : pkg_dir_(std::move(pkg_dir)),
      downloads_dir_(std::move(downloads_dir)),
      state_path_(std::move(state_path)) {}

int DownloadQueue::submit(const std::string& source_url, const std::string& torbox_key,
                          const std::string& password) {
  const std::string name = filename_from_url(source_url);
  std::lock_guard<std::mutex> lock(mutex_);

  // Claimed paths of in-flight jobs count as taken, and so does an existing
  // ".part" from an interrupted transfer.
  std::vector<std::string> claimed;
  claimed.reserve(jobs_.size());
  for (const DownloadJob& job : jobs_) claimed.push_back(job.save_path);
  auto taken = [&claimed](const std::string& p) {
    if (std::filesystem::exists(p) || std::filesystem::exists(p + ".part")) return true;
    for (const std::string& c : claimed) {
      if (c == p) return true;
    }
    return false;
  };

  DownloadJob job;
  job.source_url = source_url;
  job.display_name = name;
  job.torbox_key = torbox_key;
  job.password = password;
  job.save_path = unique_path(destination_dir(name, pkg_dir_, downloads_dir_), name, taken);
  job.id = next_id_++;
  jobs_.push_back(job);
  dirty_ = true;
  return job.id;
}

std::vector<DownloadJob> DownloadQueue::snapshot() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return jobs_;
}

bool DownloadQueue::next_queued(DownloadJob& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (DownloadJob& job : jobs_) {
    if (job.state == JobState::Queued) {
      job.state = JobState::Resolving;
      dirty_ = true;
      out = job;
      return true;
    }
  }
  return false;
}

void DownloadQueue::update(int id, const std::function<void(DownloadJob&)>& fn) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (DownloadJob& job : jobs_) {
    if (job.id == id) {
      const JobState before = job.state;
      fn(job);
      if (job.state != before) dirty_ = true;
      return;
    }
  }
}

void DownloadQueue::set_password(int id, const std::string& password) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (DownloadJob& job : jobs_) {
    if (job.id != id) continue;
    job.password = password;
    job.error.clear();
    job.note.clear();
    job.state = JobState::Queued;
    dirty_ = true;
    return;
  }
}

void DownloadQueue::load() {
  if (state_path_.empty()) return;
  std::ifstream f(state_path_, std::ios::binary);
  if (!f) return;
  std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  cJSON* root = cJSON_Parse(text.c_str());
  if (!cJSON_IsArray(root)) {
    cJSON_Delete(root);
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  cJSON* item = nullptr;
  cJSON_ArrayForEach(item, root) {
    DownloadJob job;
    auto number = [&](const char* key, unsigned long& out) {
      if (cJSON* v = cJSON_GetObjectItemCaseSensitive(item, key); cJSON_IsNumber(v)) {
        out = static_cast<unsigned long>(v->valuedouble);
      }
    };
    auto integer = [&](const char* key, int& out) {
      if (cJSON* v = cJSON_GetObjectItemCaseSensitive(item, key); cJSON_IsNumber(v)) {
        out = v->valueint;
      }
    };
    auto text_field = [&](const char* key, std::string& out) {
      if (cJSON* v = cJSON_GetObjectItemCaseSensitive(item, key); cJSON_IsString(v)) {
        out = v->valuestring;
      }
    };
    integer("id", job.id);
    text_field("source_url", job.source_url);
    text_field("display_name", job.display_name);
    text_field("save_path", job.save_path);
    number("total_bytes", job.total_bytes);
    number("done_bytes", job.done_bytes);
    text_field("error", job.error);
    text_field("note", job.note);
    text_field("torbox_key", job.torbox_key);
    text_field("password", job.password);
    int state = 0;
    integer("state", state);
    job.state = static_cast<JobState>(state);
    // Legacy jobs picked their path from the source URL before TorBox
    // revealed the real name; fix them up so installs stay reachable.
    if (job.state == JobState::Done && !is_package_filename(job.save_path) &&
        is_package_filename(job.display_name)) {
      job.save_path = pkg_dir_ + "/" + job.display_name;
    }
    // Interrupted transfers restart from zero (partial files are cleaned up).
    if (job.state == JobState::Resolving || job.state == JobState::Downloading) {
      job.state = JobState::Queued;
      job.done_bytes = 0;
      job.speed_bps = 0;
      job.error.clear();
      job.note.clear();
    }
    if (job.id >= next_id_) next_id_ = job.id + 1;
    jobs_.push_back(job);
  }
  cJSON_Delete(root);
}

void DownloadQueue::save_if_dirty() {
  if (state_path_.empty() || !dirty_.exchange(false)) return;

  std::vector<DownloadJob> jobs;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    jobs = jobs_;
  }

  cJSON* root = cJSON_CreateArray();
  for (const DownloadJob& job : jobs) {
    cJSON* item = cJSON_CreateObject();
    cJSON_AddNumberToObject(item, "id", job.id);
    cJSON_AddStringToObject(item, "source_url", job.source_url.c_str());
    cJSON_AddStringToObject(item, "display_name", job.display_name.c_str());
    cJSON_AddStringToObject(item, "save_path", job.save_path.c_str());
    cJSON_AddNumberToObject(item, "total_bytes", static_cast<double>(job.total_bytes));
    cJSON_AddNumberToObject(item, "done_bytes", static_cast<double>(job.done_bytes));
    cJSON_AddNumberToObject(item, "state", static_cast<int>(job.state));
    cJSON_AddStringToObject(item, "error", job.error.c_str());
    cJSON_AddStringToObject(item, "note", job.note.c_str());
    cJSON_AddStringToObject(item, "torbox_key", job.torbox_key.c_str());
    cJSON_AddStringToObject(item, "password", job.password.c_str());
    cJSON_AddItemToArray(root, item);
  }

  char* text = cJSON_PrintUnformatted(root);
  if (text) {
    std::ofstream f(state_path_, std::ios::binary | std::ios::trunc);
    f << text;
    cJSON_free(text);
  }
  cJSON_Delete(root);
}

void DownloadQueue::cancel() { cancel_ = true; }

bool DownloadQueue::cancelled() const { return cancel_.load(); }

void DownloadQueue::prepare_directories() {
  for (const std::string& dir : {pkg_dir_, downloads_dir_}) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
      const std::string path = entry.path().string();
      const std::string name = entry.path().filename().string();
      if (name.size() > 5 && name.compare(name.size() - 5, 5, ".part") == 0) {
        std::filesystem::remove(path, ec);
      }
    }
  }
}

const std::string& DownloadQueue::pkg_dir() const { return pkg_dir_; }
const std::string& DownloadQueue::downloads_dir() const { return downloads_dir_; }
