#pragma once
#include <string>

#include "app_info.h"

struct Config {
  std::string torboxApiKey;
  bool insecureTls = false;
  // Diagnostic switches, edited over FTP to bisect console-only crashes.
  bool singleConnection = false;
  bool freezeUiWhileDownloading = false;
  int parallelConnections = 4;
  bool serializeHttpSetup = false;
};

// Missing file: defaults. Corrupt file: defaults + copy kept at path ".bak".
Config config_load(const std::string& path);

// Creates parent directories as needed.
bool config_save(const Config& cfg, const std::string& path);
