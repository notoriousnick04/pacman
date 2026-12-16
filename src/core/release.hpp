#pragma once
#include <string>

struct ReleaseInfo {
  std::string tag;         // e.g. "v0.2.0"
  std::string pkgUrl;      // browser_download_url of the chosen .pkg asset
  std::string pkgName;     // asset name
  std::string manifestUrl; // update.json asset url
  std::string body;        // release body
  std::string minUpdater;  // from a "min-updater: x.y.z" line in body
  bool hasPkg() const { return !pkgUrl.empty(); }
};

bool parse_latest_release(const std::string& json, ReleaseInfo& out);

struct UpdateManifest {
  std::string version;
  std::string pkgUrl;
  unsigned long pkgSize = 0;
  std::string minUpdater;
};

bool parse_update_manifest(const std::string& json, UpdateManifest& out);
