#include "harness.hpp"
#include "core/update.hpp"

static HttpGetFn fake_http(std::string manifest) {
  return [manifest](const std::string& url) -> HttpResult {
    if (url.find("update.json") == std::string::npos) return {404, "", "not found"};
    if (manifest.empty()) return {0, "", "connection refused"};
    return {200, manifest, ""};
  };
}

static const char* kMan = R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})";

TEST(newer_manifest_is_available) {
  auto r = check_for_update("o/r", {0, 1, 0}, fake_http(kMan));
  CHECK(r.status == UpdateCheck::Status::Available);
  CHECK_EQ(r.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(r.pkgSize, 123ul);
}

TEST(same_version_is_up_to_date) {
  auto r = check_for_update("o/r", {0, 2, 0}, fake_http(kMan));
  CHECK(r.status == UpdateCheck::Status::UpToDate);
}

TEST(network_error_is_reported) {
  auto r = check_for_update("o/r", {0, 1, 0}, fake_http(""));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(!r.error.empty());
}

TEST(min_updater_guard_requires_manual_update) {
  std::string man = R"({"version":"9.0.0","minUpdater":"0.5.0","pkg":{"url":"https://x/p.pkg","size":123}})";
  auto r = check_for_update("o/r", {0, 1, 0}, fake_http(man));
  CHECK(r.status == UpdateCheck::Status::ManualRequired);
}

TEST(invalid_manifest_is_an_error) {
  auto r = check_for_update("o/r", {0, 1, 0}, fake_http(R"({"version":"0.2.0"})"));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(!r.error.empty());
}
