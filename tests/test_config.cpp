#include "harness.hpp"
#include "core/config.hpp"
#include <filesystem>
#include <fstream>

static std::string tmp(const char* name) {
  auto p = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(p);
  return p.string();
}

TEST(missing_file_gives_defaults) {
  Config c = config_load(tmp("pacman_cfg_missing") + "/config.json");
  CHECK_EQ(c.updateRepo, std::string("notoriousnick04/pacman"));
  CHECK(!c.skipUpdateCheck);
}

TEST(round_trips) {
  std::string p = tmp("pacman_cfg_rt") + "/config.json";
  Config c; c.skipUpdateCheck = true; c.torboxApiKey = "secret";
  CHECK(config_save(c, p));
  Config r = config_load(p);
  CHECK(r.skipUpdateCheck);
  CHECK_EQ(r.torboxApiKey, std::string("secret"));
}

TEST(corrupt_file_is_backed_up) {
  std::string dir = tmp("pacman_cfg_bad"); std::filesystem::create_directories(dir);
  std::string p = dir + "/config.json";
  std::ofstream(p) << "{ not json";
  Config c = config_load(p);
  CHECK_EQ(c.updateRepo, std::string("notoriousnick04/pacman"));
  CHECK(std::filesystem::exists(p + ".bak"));
}

TEST(unknown_keys_ignored) {
  std::string dir = tmp("pacman_cfg_unk"); std::filesystem::create_directories(dir);
  std::string p = dir + "/config.json";
  std::ofstream(p) << R"({"skipUpdateCheck": true, "futureKey": 42})";
  Config c = config_load(p);
  CHECK(c.skipUpdateCheck);
}
