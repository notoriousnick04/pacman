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

TEST(formats_speed) {
  CHECK_EQ(format_speed(2u * 1024 * 1024), std::string("2.0 MB/s"));
  CHECK_EQ(format_speed(0), std::string(""));
}
