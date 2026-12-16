#pragma once
#include <string>

#include "app_info.h"

struct Config {
  bool skipUpdateCheck = false;
  std::string updateRepo = app::kUpdateRepo;
  std::string torboxApiKey;
  bool insecureTls = false;
};

// Missing file: defaults. Corrupt file: defaults + copy kept at path ".bak".
Config config_load(const std::string& path);

// Creates parent directories as needed.
bool config_save(const Config& cfg, const std::string& path);
