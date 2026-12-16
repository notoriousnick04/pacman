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

// 0 when the speed is unknown or the transfer is finished.
unsigned long eta_seconds(unsigned long total, unsigned long done, unsigned long speed_bps);

std::string format_speed(unsigned long speed_bps);  // "2.4 MB/s", "" for 0
std::string format_eta(unsigned long seconds);      // "3:20", "1:02:00"
