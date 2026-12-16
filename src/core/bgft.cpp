#include "core/bgft.hpp"

#include <cstdio>

namespace {

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

}  // namespace

std::string bgft_error_message(int code) {
  switch (static_cast<unsigned>(code)) {
    case 0x80990088u: return "Package already installed";
    case 0x80990086u: return "Old download in the notification list - clear it first";
    case 0x80990039u:
    case 0x80A30026u: return "Insufficient storage space";
    case 0x80990085u: return "Insufficient storage space (non-fragmented)";
    default: return "BGFT error " + hex(code);
  }
}
