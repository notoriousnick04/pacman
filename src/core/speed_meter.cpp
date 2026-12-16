#include "core/speed_meter.hpp"

#include <cstdio>

void speed_meter_update(SpeedMeter& meter, unsigned long bytes, uint32_t now_ms) {
  if (meter.last_ms == 0) {
    meter.last_ms = now_ms ? now_ms : 1;
    meter.last_bytes = bytes;
    return;
  }
  const uint32_t elapsed = now_ms - meter.last_ms;
  if (elapsed < 500) return;

  const unsigned long delta = bytes > meter.last_bytes ? bytes - meter.last_bytes : 0;
  meter.speed_bps = delta * 1000 / elapsed;
  meter.last_ms = now_ms;
  meter.last_bytes = bytes;
}

unsigned long eta_seconds(unsigned long total, unsigned long done, unsigned long speed_bps) {
  if (speed_bps == 0 || total <= done) return 0;
  return (total - done) / speed_bps;
}

std::string format_speed(unsigned long speed_bps) {
  if (speed_bps == 0) return "";
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.1f MB/s", static_cast<double>(speed_bps) / (1024.0 * 1024.0));
  return buf;
}

std::string format_eta(unsigned long seconds) {
  char buf[32];
  const unsigned long h = seconds / 3600;
  const unsigned long m = (seconds % 3600) / 60;
  const unsigned long s = seconds % 60;
  if (h > 0) {
    std::snprintf(buf, sizeof(buf), "%lu:%02lu:%02lu", h, m, s);
  } else {
    std::snprintf(buf, sizeof(buf), "%lu:%02lu", m, s);
  }
  return buf;
}
