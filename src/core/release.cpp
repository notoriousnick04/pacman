#include "core/release.hpp"

#include <cctype>

#include "cJSON.h"

namespace {



std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}


}  // namespace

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
