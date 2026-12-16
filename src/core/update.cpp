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
  // The manifest is served from raw.githubusercontent.com on purpose: tiny
  // headers, no redirects. github.com release download URLs send headers
  // larger than libSceHttp's limit (SCE_HTTP_ERROR_TOO_LARGE_RESPONSE_HEADER).
  const std::string manifestUrl =
      "https://raw.githubusercontent.com/" + repo + "/main/update.json";
  HttpResult response = http(manifestUrl);
  if (!response.ok()) {
    return error(response.error.empty() ? "HTTP " + std::to_string(response.status)
                                       : response.error);
  }

  UpdateManifest manifest;
  if (!parse_update_manifest(response.body, manifest)) {
    return error("invalid update manifest");
  }

  Version latest;
  if (!parse_version(manifest.version, latest)) {
    return error("invalid version in update manifest");
  }

  UpdateCheck r;
  r.latest = latest;
  r.pkgUrl = manifest.pkgUrl;
  r.pkgSize = manifest.pkgSize;

  if (!manifest.minUpdater.empty()) {
    Version minVersion;
    if (parse_version(manifest.minUpdater, minVersion) &&
        compare_version(minVersion, current) > 0) {
      r.status = UpdateCheck::Status::ManualRequired;
      r.error = "update required manually: min-updater " + manifest.minUpdater;
      return r;
    }
  }

  r.status = compare_version(latest, current) > 0 ? UpdateCheck::Status::Available
                                                 : UpdateCheck::Status::UpToDate;
  return r;
}
