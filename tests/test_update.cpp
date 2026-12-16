#include "harness.hpp"
#include "core/update.hpp"

static HttpGetFn fake_http(std::string latest, std::string manifest) {
  return [latest, manifest](const std::string& url) -> HttpResult {
    if (url.find("api.github.com") != std::string::npos) {
      if (latest.empty()) return {0, "", "connection refused"};
      return {200, latest, ""};
    }
    if (url.find("update.json") != std::string::npos) return {200, manifest, ""};
    return {404, "", "not found"};
  };
}

static const char* kRel = R"({"tag_name":"v0.2.0","body":"",
  "assets":[{"name":"pacman-v0.2.0.pkg","browser_download_url":"https://x/p.pkg"},
            {"name":"update.json","browser_download_url":"https://x/update.json"}]})";
static const char* kMan = R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})";

TEST(newer_release_is_available) {
  auto r = check_for_update("o/r", {0,1,0}, fake_http(kRel, kMan));
  CHECK(r.status == UpdateCheck::Status::Available);
  CHECK_EQ(r.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(r.pkgSize, 123ul);
}

TEST(same_version_is_up_to_date) {
  auto r = check_for_update("o/r", {0,2,0}, fake_http(kRel, kMan));
  CHECK(r.status == UpdateCheck::Status::UpToDate);
}

TEST(network_error_is_reported) {
  auto r = check_for_update("o/r", {0,1,0}, fake_http("", ""));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(!r.error.empty());
}

TEST(min_updater_guard_requires_manual_update) {
  std::string rel = R"({"tag_name":"v9.0.0","body":"min-updater: 0.5.0","assets":[
    {"name":"pacman-v9.0.0.pkg","browser_download_url":"https://x/p.pkg"},
    {"name":"update.json","browser_download_url":"https://x/update.json"}]})";
  auto r = check_for_update("o/r", {0,1,0}, fake_http(rel, kMan));
  CHECK(r.status == UpdateCheck::Status::ManualRequired);
}

TEST(missing_pkg_asset_is_an_error) {
  std::string rel = R"({"tag_name":"v0.2.0","assets":[]})";
  auto r = check_for_update("o/r", {0,1,0}, fake_http(rel, kMan));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(r.error.find("package") != std::string::npos);
}

TEST(missing_manifest_is_a_clear_error) {
  std::string rel = R"({"tag_name":"v0.2.0","assets":[
    {"name":"pacman-v0.2.0.pkg","browser_download_url":"https://x/p.pkg"}]})";
  auto r = check_for_update("o/r", {0,1,0}, fake_http(rel, kMan));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(r.error.find("update.json") != std::string::npos);
}
