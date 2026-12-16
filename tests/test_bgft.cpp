#include "harness.hpp"
#include "core/bgft.hpp"

TEST(maps_known_bgft_errors) {
  CHECK(bgft_error_message((int)0x80990088).find("already installed") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990086).find("notification") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990039).find("storage") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990085).find("storage") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990001).find("0x80990001") != std::string::npos);
}
