#include "core/update.hpp"

#include "core/release.hpp"

namespace {

UpdateCheck error(const std::string& message) {
  UpdateCheck r;
  r.status = UpdateCheck::Status::Error;
  r.error = message;
  return r;
}

}  // namespace

UpdateCheck check_for_update(const std::string& repo, const Version& current, const HttpGetFn& http) {
  const std::string apiUrl = "https://api.github.com/repos/" + repo + "/releases/latest";
  HttpResult response = http(apiUrl);
  if (!response.ok()) {
    return error(response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error);
  }

  ReleaseInfo release;
  if (!parse_latest_release(response.body, release)) {
    return error("invalid release response");
  }

  Version latest;
  if (!parse_version(release.tag, latest)) {
    return error("invalid release tag: " + release.tag);
  }

  if (!release.hasPkg()) {
    return error("no package in the latest release");
  }

  if (!release.minUpdater.empty()) {
    Version minVersion;
    if (parse_version(release.minUpdater, minVersion) &&
        compare_version(minVersion, current) > 0) {
      UpdateCheck r;
      r.status = UpdateCheck::Status::ManualRequired;
      r.latest = latest;
      r.pkgUrl = release.pkgUrl;
      r.error = "update required manually: min-updater " + release.minUpdater;
      return r;
    }
  }

  if (release.manifestUrl.empty()) {
    return error("no update manifest (update.json) in the latest release");
  }

  HttpResult manifestResponse = http(release.manifestUrl);
  if (!manifestResponse.ok()) {
    return error("update manifest download failed: " +
                 (manifestResponse.error.empty() ? "HTTP " + std::to_string(manifestResponse.status)
                                                 : manifestResponse.error));
  }

  UpdateManifest manifest;
  if (!parse_update_manifest(manifestResponse.body, manifest)) {
    return error("invalid update manifest");
  }

  UpdateCheck r;
  r.latest = latest;
  r.pkgUrl = manifest.pkgUrl;
  r.pkgSize = manifest.pkgSize;
  r.status = compare_version(latest, current) > 0 ? UpdateCheck::Status::Available
                                                 : UpdateCheck::Status::UpToDate;
  return r;
}
