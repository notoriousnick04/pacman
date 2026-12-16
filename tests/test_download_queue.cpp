#include "harness.hpp"
#include "core/download_queue.hpp"
#include <filesystem>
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
