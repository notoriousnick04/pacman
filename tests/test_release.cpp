#include "harness.hpp"
#include "core/release.hpp"

static const char* kRelease = R"({
  "tag_name": "v0.2.0",
  "body": "Notes\nmin-updater: 0.1.0\nmore",
  "assets": [
    {"name": "update.json", "browser_download_url": "https://x/update.json"},
    {"name": "pacman-v0.2.0.pkg", "browser_download_url": "https://x/pacman-v0.2.0.pkg"},
    {"name": "source.zip", "browser_download_url": "https://x/source.zip"}
  ]
})";

TEST(parses_release_assets_and_guard) {
  ReleaseInfo r;
  CHECK(parse_latest_release(kRelease, r));
  CHECK_EQ(r.tag, std::string("v0.2.0"));
  CHECK_EQ(r.pkgUrl, std::string("https://x/pacman-v0.2.0.pkg"));
  CHECK_EQ(r.manifestUrl, std::string("https://x/update.json"));
  CHECK_EQ(r.minUpdater, std::string("0.1.0"));
}

TEST(prefers_pacman_named_pkg) {
  ReleaseInfo r;
  CHECK(parse_latest_release(R"({"tag_name":"v1.0.0","assets":[
    {"name":"other.pkg","browser_download_url":"https://x/other.pkg"},
    {"name":"pacman-v1.0.0.pkg","browser_download_url":"https://x/pacman.pkg"}]})", r));
  CHECK_EQ(r.pkgUrl, std::string("https://x/pacman.pkg"));
}

TEST(no_pkg_asset_is_not_an_error_to_parse) {
  ReleaseInfo r;
  CHECK(parse_latest_release(R"({"tag_name":"v1.0.0","assets":[]})", r));
  CHECK(!r.hasPkg());
}

TEST(rejects_malformed_json) {
  ReleaseInfo r;
  CHECK(!parse_latest_release("not json", r));
}

TEST(parses_update_manifest) {
  UpdateManifest m;
  CHECK(parse_update_manifest(R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})", m));
  CHECK_EQ(m.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(m.pkgSize, 123ul);
}
