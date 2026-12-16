#include "harness.hpp"
#include "core/release.hpp"

TEST(parses_update_manifest) {
  UpdateManifest m;
  CHECK(parse_update_manifest(R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})", m));
  CHECK_EQ(m.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(m.pkgSize, 123ul);
}

TEST(parses_manifest_min_updater) {
  UpdateManifest m;
  CHECK(parse_update_manifest(
      R"({"version":"0.2.0","minUpdater":"0.1.5","pkg":{"url":"https://x/p.pkg","size":1}})", m));
  CHECK_EQ(m.minUpdater, std::string("0.1.5"));
}

TEST(rejects_manifest_without_pkg_url) {
  UpdateManifest m;
  CHECK(!parse_update_manifest(R"({"version":"0.2.0"})", m));
}
