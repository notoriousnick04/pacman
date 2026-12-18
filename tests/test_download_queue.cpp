#include "harness.hpp"
#include "core/download_queue.hpp"
#include <filesystem>
#include <fstream>
#include <set>

TEST(filename_from_url_cases) {
  CHECK_EQ(filename_from_url("https://x/a/b%20c.pkg?token=1"), std::string("b c.pkg"));
  CHECK_EQ(filename_from_url("https://x/"), std::string("download.bin"));
  CHECK_EQ(filename_from_url("https://x/a/..%2Fevil"), std::string("evil"));
}

TEST(package_detection) {
  CHECK(is_package_filename("GAME.PKG"));
  CHECK(!is_package_filename("game.zip"));
}

TEST(unique_path_suffixes) {
  std::set<std::string> taken = {"/d/a.pkg", "/d/a (1).pkg"};
  auto exists = [&](const std::string& p) { return taken.count(p) != 0; };
  CHECK_EQ(unique_path("/d", "a.pkg", exists), std::string("/d/a (2).pkg"));
}

TEST(submit_routes_and_numbers) {
  DownloadQueue q("/data/pkg", "/data/pacman/downloads");
  int first = q.submit("https://x/game.pkg", "key");
  int second = q.submit("https://x/other.zip", "");
  CHECK_EQ(first + 1, second);
  auto jobs = q.snapshot();
  CHECK(jobs[0].save_path.find("/data/pkg/") == 0);
  CHECK(jobs[1].save_path.find("/data/pacman/downloads/") == 0);
  CHECK_EQ(jobs[0].torbox_key, std::string("key"));
}

TEST(next_queued_in_order) {
  DownloadQueue q("/p", "/d");
  q.submit("https://x/1.pkg", "");
  q.submit("https://x/2.pkg", "");
  DownloadJob job;
  CHECK(q.next_queued(job));
  CHECK_EQ(job.display_name, std::string("1.pkg"));
  CHECK(job.state == JobState::Resolving);
  CHECK(q.next_queued(job));
  CHECK_EQ(job.display_name, std::string("2.pkg"));
  CHECK(!q.next_queued(job));
}

TEST(update_and_cancel) {
  DownloadQueue q("/p", "/d");
  int id = q.submit("https://x/1.pkg", "");
  q.update(id, [](DownloadJob& j) { j.state = JobState::Downloading; j.done_bytes = 10; });
  CHECK(q.snapshot()[0].done_bytes == 10);
  CHECK(!q.cancelled());
  q.cancel();
  CHECK(q.cancelled());
}

TEST(same_basename_gets_distinct_paths) {
  DownloadQueue q("/p", "/d");
  q.submit("https://host1/update.pkg", "");
  q.submit("https://host2/update.pkg", "");
  auto jobs = q.snapshot();
  CHECK(jobs[0].save_path != jobs[1].save_path);
}

TEST(prepare_directories_creates_and_cleans) {
  auto root = std::filesystem::temp_directory_path() / "pacman_prep";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "pkg");
  std::filesystem::create_directories(root / "dl");
  std::ofstream(root / "pkg" / "stale.pkg.part");
  std::ofstream(root / "pkg" / "keep.pkg");
  DownloadQueue q((root / "pkg").string(), (root / "dl").string());
  q.prepare_directories();
  CHECK(std::filesystem::exists(root / "pkg"));
  CHECK(std::filesystem::exists(root / "dl"));
  CHECK(!std::filesystem::exists(root / "pkg" / "stale.pkg.part"));
  CHECK(std::filesystem::exists(root / "pkg" / "keep.pkg"));
}

TEST(sanitizes_remote_names) {
  CHECK_EQ(sanitize_filename("../../config.json"), std::string("config.json"));
  CHECK_EQ(sanitize_filename("folder/file.pkg"), std::string("file.pkg"));
  CHECK_EQ(sanitize_filename(""), std::string("download.bin"));
}

TEST(routes_by_final_name) {
  CHECK_EQ(destination_dir("game.pkg", "/data/pkg", "/data/dl"), std::string("/data/pkg"));
  CHECK_EQ(destination_dir("movie.mp4", "/data/pkg", "/data/dl"), std::string("/data/dl"));
}

TEST(submit_stores_password) {
  DownloadQueue q("/p", "/d");
  q.submit("https://x/1.pkg", "key", "secret");
  CHECK_EQ(q.snapshot()[0].password, std::string("secret"));
}

TEST(explains_password_errors) {
  CHECK(explain_job_error("HTTP 401").find("PASSWORD") != std::string::npos);
  CHECK(explain_job_error("HTTP 403").find("PASSWORD") != std::string::npos);
  CHECK(explain_job_error("TorBox: invalid password").find("PASSWORD") != std::string::npos);
  CHECK_EQ(explain_job_error("HTTP 404"), std::string("HTTP 404"));
  CHECK_EQ(explain_job_error(""), std::string(""));
}

TEST(password_required_job_retries_with_password) {
  DownloadQueue q("/p", "/d");
  int id = q.submit("https://x/1.pkg", "key");
  DownloadJob job;
  q.next_queued(job);
  q.update(id, [](DownloadJob& j) {
    j.state = JobState::PasswordRequired;
    j.error = "TorBox: password required";
  });
  q.set_password(id, "hunter2");
  const DownloadJob& updated = q.snapshot()[0];
  CHECK(updated.state == JobState::Queued);
  CHECK_EQ(updated.password, std::string("hunter2"));
  CHECK(updated.error.empty());
}

TEST(queue_persists_across_instances) {
  auto dir = std::filesystem::temp_directory_path() / "pacman_qstate";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::string state = (dir / "queue.json").string();
  {
    DownloadQueue q((dir / "pkg").string(), (dir / "dl").string(), state);
    q.prepare_directories();
    q.submit("https://x/a.pkg", "key", "pw");
    q.save_if_dirty();
  }
  DownloadQueue q2((dir / "pkg").string(), (dir / "dl").string(), state);
  q2.load();
  auto jobs = q2.snapshot();
  CHECK_EQ(jobs.size(), size_t(1));
  CHECK_EQ(jobs[0].source_url, std::string("https://x/a.pkg"));
  CHECK_EQ(jobs[0].password, std::string("pw"));
  CHECK_EQ(q2.submit("https://x/b.pkg", ""), jobs[0].id + 1);
}

TEST(interrupted_jobs_requeue_on_load) {
  auto dir = std::filesystem::temp_directory_path() / "pacman_qstate2";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::string state = (dir / "queue.json").string();
  {
    DownloadQueue q((dir / "pkg").string(), (dir / "dl").string(), state);
    q.prepare_directories();
    int id = q.submit("https://x/a.pkg", "");
    DownloadJob job;
    q.next_queued(job);
    q.update(id, [](DownloadJob& j) { j.state = JobState::Downloading; j.done_bytes = 99; });
    q.save_if_dirty();
  }
  DownloadQueue q2((dir / "pkg").string(), (dir / "dl").string(), state);
  q2.load();
  const DownloadJob& job = q2.snapshot()[0];
  CHECK(job.state == JobState::Queued);
  CHECK_EQ(job.done_bytes, 0ul);
}

TEST(legacy_done_job_migrates_to_pkg_path) {
  auto dir = std::filesystem::temp_directory_path() / "pacman_qstate3";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const std::string state = (dir / "queue.json").string();
  {
    DownloadQueue q((dir / "pkg").string(), (dir / "dl").string(), state);
    q.prepare_directories();
    int id = q.submit("https://host/file", "");
    q.update(id, [](DownloadJob& j) {
      j.state = JobState::Done;
      j.display_name = "real-name.pkg";
    });
    q.save_if_dirty();
  }
  DownloadQueue q2((dir / "pkg").string(), (dir / "dl").string(), state);
  q2.load();
  const DownloadJob& job = q2.snapshot()[0];
  CHECK_EQ(job.save_path, (std::filesystem::path(dir) / "pkg" / "real-name.pkg").string());
}
