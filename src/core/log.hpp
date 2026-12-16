#pragma once
#include <cstdarg>
#include <cstdio>
#include <string>
#include <sys/stat.h>

#include "app_info.h"

// Milestone log: /data/pacman/pacman.log (PS4 only; host code never calls it).
inline void app_log(const char* fmt, ...) {
  mkdir(app::kDataDir, 0777);
  FILE* f = std::fopen((std::string(app::kDataDir) + "/pacman.log").c_str(), "a");
  if (!f) return;
  va_list args;
  va_start(args, fmt);
  std::vfprintf(f, fmt, args);
  va_end(args);
  std::fputc('\n', f);
  std::fclose(f);
}
