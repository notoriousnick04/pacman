#include "harness.hpp"
#include "core/speed_meter.hpp"

TEST(speed_first_sample_is_baseline) {
  SpeedMeter m;
  speed_meter_update(m, 1000, 100);
  CHECK_EQ(m.speed_bps, 0ul);
}

TEST(speed_after_one_second) {
  SpeedMeter m;
  speed_meter_update(m, 1000, 100);
  speed_meter_update(m, 1000 + 2 * 1024 * 1024, 1100);
  CHECK_EQ(m.speed_bps, 2ul * 1024 * 1024);
}

TEST(eta_from_speed) {
  CHECK_EQ(eta_seconds(10u * 1024 * 1024, 2u * 1024 * 1024, 2u * 1024 * 1024), 4ul);
  CHECK_EQ(eta_seconds(10, 2, 0), 0ul);
  CHECK_EQ(eta_seconds(10, 20, 5), 0ul);
}

TEST(formats_speed_and_eta) {
  CHECK_EQ(format_speed(2u * 1024 * 1024), std::string("2.0 MB/s"));
  CHECK_EQ(format_speed(0), std::string(""));
  CHECK_EQ(format_eta(200), std::string("3:20"));
  CHECK_EQ(format_eta(3720), std::string("1:02:00"));
}
