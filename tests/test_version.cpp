#include "harness.hpp"
#include "core/version.hpp"

TEST(parses_v_prefixed_tag) {
  Version v;
  CHECK(parse_version("v0.2.0", v));
  CHECK_EQ(v.major, 0); CHECK_EQ(v.minor, 2); CHECK_EQ(v.patch, 0);
}

TEST(parses_two_components_as_zero_patch) {
  Version v;
  CHECK(parse_version("1.2", v));
  CHECK_EQ(v.patch, 0);
}

TEST(ignores_pre_release_suffix) {
  Version v;
  CHECK(parse_version("0.1.0-beta.2", v));
  CHECK_EQ(v.minor, 1);
}

TEST(rejects_garbage) {
  Version v;
  CHECK(!parse_version("banana", v));
  CHECK(!parse_version("", v));
  CHECK(!parse_version("1.2.3.4", v));
}

TEST(compares_versions) {
  CHECK_EQ(compare_version({0, 2, 0}, {0, 1, 9}), 1);
  CHECK_EQ(compare_version({0, 1, 0}, {0, 1, 0}), 0);
  CHECK_EQ(compare_version({1, 0, 0}, {1, 0, 1}), -1);
}
