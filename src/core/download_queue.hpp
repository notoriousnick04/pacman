#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

enum class JobState { Queued, Resolving, Downloading, PasswordRequired, Done, Failed };
const char* job_state_name(JobState state);

struct DownloadJob {
  int id = 0;
  std::string source_url;
  std::string display_name;
  std::string save_path;
  unsigned long total_bytes = 0;
  unsigned long done_bytes = 0;
  unsigned long speed_bps = 0;
  JobState state = JobState::Queued;
  std::string note;   // progress hint, e.g. "torbox: downloading"
  std::string error;
  std::string torbox_key;
  std::string password;  // hoster password, sent to TorBox
};

// Basename + character whitelist; "download.bin" when nothing is left.
std::string sanitize_filename(const std::string& raw);

// Sanitized file name from a URL ("download.bin" when there is none).
std::string filename_from_url(const std::string& url);

// The directory a finished file belongs to (.pkg goes to pkg_dir).
std::string destination_dir(const std::string& name, const std::string& pkg_dir,
                            const std::string& downloads_dir);

// Case-insensitive ".pkg" check.
bool is_package_filename(const std::string& name);

// Turns a raw transfer error into something a person can act on.
std::string explain_job_error(const std::string& raw);

// dir/name, or dir/stem (n).ext for the first n that does not exist.
std::string unique_path(const std::string& dir, const std::string& name,
                        const std::function<bool(const std::string&)>& exists);

class DownloadQueue {
 public:
  // state_path: where the queue is persisted ("" disables persistence).
  DownloadQueue(std::string pkg_dir, std::string downloads_dir, std::string state_path = "");

  int submit(const std::string& source_url, const std::string& torbox_key,
             const std::string& password = "");

  std::vector<DownloadJob> snapshot() const;

  // Takes the oldest queued job, marks it Resolving, returns a copy.
  bool next_queued(DownloadJob& out);

  void update(int id, const std::function<void(DownloadJob&)>& fn);

  // Stores the password and queues the job again.
  void set_password(int id, const std::string& password);

  void cancel();
  bool cancelled() const;

  // Creates both directories and removes stale ".part" files (crashed runs).
  void prepare_directories();

  const std::string& pkg_dir() const;
  const std::string& downloads_dir() const;

  // Restores saved jobs; interrupted transfers come back Queued.
  void load();

  // Writes the queue when anything changed since the last save.
  void save_if_dirty();

 private:
  std::string pkg_dir_;
  std::string downloads_dir_;
  std::string state_path_;
  std::atomic<bool> dirty_{false};
  mutable std::mutex mutex_;
  std::vector<DownloadJob> jobs_;
  int next_id_ = 1;
  std::atomic<bool> cancel_{false};
};
