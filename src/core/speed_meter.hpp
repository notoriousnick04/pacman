#pragma once
#include <cstdint>
#include <string>

struct SpeedMeter {
  uint32_t last_ms = 0;
  unsigned long last_bytes = 0;
  unsigned long speed_bps = 0;  // bytes per second
};

// Feeds a progress sample; the speed updates once at least 500 ms elapsed.
void speed_meter_update(SpeedMeter& meter, unsigned long bytes, uint32_t now_ms);

std::string format_speed(unsigned long speed_bps);  // "2.4 MB/s", "" for 0
