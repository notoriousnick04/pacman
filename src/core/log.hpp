#pragma once
#include <cstdarg>
#include <cstdio>
#include <string>
#include <sys/stat.h>

#include "app_info.h"

// Milestone log: /data/pacman/pacman.log on the console, stderr on the host.
inline void app_log(const char* fmt, ...) {
#ifdef PACMAN_HOST
  va_list args;
  va_start(args, fmt);
  std::vfprintf(stderr, fmt, args);
  va_end(args);
  std::fputc('\n', stderr);
#else
  mkdir(app::kDataDir, 0777);
  FILE* f = std::fopen((std::string(app::kDataDir) + "/pacman.log").c_str(), "a");
  if (!f) return;
  va_list args;
  va_start(args, fmt);
  std::vfprintf(f, fmt, args);
  va_end(args);
  std::fputc('\n', f);
  std::fclose(f);
#endif
}
