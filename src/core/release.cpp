#include "core/release.hpp"

#include <cctype>

#include "cJSON.h"

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool ends_with(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

std::string extract_min_updater(const std::string& body) {
  size_t pos = 0;
  while (pos < body.size()) {
    size_t eol = body.find('\n', pos);
    std::string line = body.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
    std::string l = lower(trim(line));
    const std::string key = "min-updater:";
    if (l.rfind(key, 0) == 0) return trim(line.substr(line.find(':') + 1));
    if (eol == std::string::npos) break;
    pos = eol + 1;
  }
  return "";
}

}  // namespace

bool parse_latest_release(const std::string& json, ReleaseInfo& out) {
  cJSON* root = cJSON_Parse(json.c_str());
  if (!root) return false;

  bool ok = cJSON_IsObject(root) != 0;

  if (cJSON* tag = cJSON_GetObjectItemCaseSensitive(root, "tag_name"); cJSON_IsString(tag))
    out.tag = tag->valuestring;
  if (cJSON* body = cJSON_GetObjectItemCaseSensitive(root, "body"); cJSON_IsString(body))
    out.body = body->valuestring;
  out.minUpdater = extract_min_updater(out.body);

  std::string preferredPkgUrl, preferredPkgName, anyPkgUrl, anyPkgName;
  cJSON* assets = cJSON_GetObjectItemCaseSensitive(root, "assets");
  if (cJSON_IsArray(assets)) {
    cJSON* asset = nullptr;
    cJSON_ArrayForEach(asset, assets) {
      cJSON* name = cJSON_GetObjectItemCaseSensitive(asset, "name");
      cJSON* url = cJSON_GetObjectItemCaseSensitive(asset, "browser_download_url");
      if (!cJSON_IsString(name) || !cJSON_IsString(url)) continue;
      std::string n = name->valuestring;
      std::string u = url->valuestring;
      std::string ln = lower(n);
      if (n == "update.json") out.manifestUrl = u;
      if (ends_with(ln, ".pkg")) {
        if (anyPkgUrl.empty()) { anyPkgUrl = u; anyPkgName = n; }
        if (ln.rfind("pacman", 0) == 0 && preferredPkgUrl.empty()) { preferredPkgUrl = u; preferredPkgName = n; }
      }
    }
  }
  if (!preferredPkgUrl.empty()) { out.pkgUrl = preferredPkgUrl; out.pkgName = preferredPkgName; }
  else { out.pkgUrl = anyPkgUrl; out.pkgName = anyPkgName; }

  cJSON_Delete(root);
  return ok && !out.tag.empty();
}

bool parse_update_manifest(const std::string& json, UpdateManifest& out) {
  cJSON* root = cJSON_Parse(json.c_str());
  if (!root) return false;

  bool ok = true;
  if (cJSON* version = cJSON_GetObjectItemCaseSensitive(root, "version"); cJSON_IsString(version))
    out.version = version->valuestring;

  if (cJSON* minUpdater = cJSON_GetObjectItemCaseSensitive(root, "minUpdater");
      cJSON_IsString(minUpdater))
    out.minUpdater = minUpdater->valuestring;

  cJSON* pkg = cJSON_GetObjectItemCaseSensitive(root, "pkg");
  if (cJSON_IsObject(pkg)) {
    if (cJSON* url = cJSON_GetObjectItemCaseSensitive(pkg, "url"); cJSON_IsString(url))
      out.pkgUrl = url->valuestring;
    if (cJSON* size = cJSON_GetObjectItemCaseSensitive(pkg, "size"); cJSON_IsNumber(size))
      out.pkgSize = static_cast<unsigned long>(size->valuedouble);
  }
  ok = ok && !out.pkgUrl.empty();

  cJSON_Delete(root);
  return ok;
}
