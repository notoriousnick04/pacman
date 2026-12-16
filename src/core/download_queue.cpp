#include "core/download_queue.hpp"

#include <cctype>
#include <filesystem>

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
    case JobState::Paused: return "PAUSED";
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

DownloadQueue::DownloadQueue(std::string pkg_dir, std::string downloads_dir)
    : pkg_dir_(std::move(pkg_dir)), downloads_dir_(std::move(downloads_dir)) {}

int DownloadQueue::submit(const std::string& source_url, const std::string& torbox_key) {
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
  job.save_path = unique_path(destination_dir(name, pkg_dir_, downloads_dir_), name, taken);
  job.id = next_id_++;
  jobs_.push_back(job);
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
      fn(job);
      return;
    }
  }
}

void DownloadQueue::pause(int id) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (DownloadJob& job : jobs_) {
    if (job.id != id) continue;
    if (job.state == JobState::Queued) {
      job.state = JobState::Paused;
    } else if (job.state == JobState::Downloading || job.state == JobState::Resolving) {
      job.pause_requested = true;
    }
    return;
  }
}

void DownloadQueue::resume(int id) {
  std::lock_guard<std::mutex> lock(mutex_);
  for (DownloadJob& job : jobs_) {
    if (job.id != id) continue;
    if (job.state == JobState::Paused) {
      job.state = JobState::Queued;
      job.pause_requested = false;
    }
    return;
  }
}

bool DownloadQueue::pause_requested(int id) const {
  std::lock_guard<std::mutex> lock(mutex_);
  for (const DownloadJob& job : jobs_) {
    if (job.id == id) return job.pause_requested;
  }
  return false;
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
