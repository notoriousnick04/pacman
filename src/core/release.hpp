#pragma once
#include <string>

struct UpdateManifest {
  std::string version;
  std::string pkgUrl;
  unsigned long pkgSize = 0;
  std::string minUpdater;
};

bool parse_update_manifest(const std::string& json, UpdateManifest& out);
