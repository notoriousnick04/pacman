#pragma once
#include <cstdarg>
#include <cstdio>
#include <sys/stat.h>

#include "app_info.h"

// Milestone log: /data/pacman/pacman.log on the console, stderr on the host.
// Deliberately allocation-free (fixed buffer + snprintf): it is also used from
// crash handlers, where allocating could deadlock.
// Starts a fresh log file for this launch.
inline void app_log_reset() {
#ifndef PACMAN_HOST
  char path[128];
  std::snprintf(path, sizeof(path), "%s/pacman.log", app::kDataDir);
  mkdir(app::kDataDir, 0777);
  if (FILE* f = std::fopen(path, "w")) std::fclose(f);
#endif
}

inline void app_log(const char* fmt, ...) {
#ifdef PACMAN_HOST
  va_list args;
  va_start(args, fmt);
  std::vfprintf(stderr, fmt, args);
  va_end(args);
  std::fputc('\n', stderr);
#else
  char path[128];
  std::snprintf(path, sizeof(path), "%s/pacman.log", app::kDataDir);
  mkdir(app::kDataDir, 0777);
  FILE* f = std::fopen(path, "a");
  if (!f) return;
  va_list args;
  va_start(args, fmt);
  std::vfprintf(f, fmt, args);
  va_end(args);
  std::fputc('\n', f);
  std::fclose(f);
#endif
}
