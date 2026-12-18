#include "core/config.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "cJSON.h"

namespace {

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void read_bool(cJSON* root, const char* key, bool& out) {
  cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
  if (cJSON_IsBool(v)) out = cJSON_IsTrue(v) != 0;
}

void read_int(cJSON* root, const char* key, int& out) {
  cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
  if (cJSON_IsNumber(v)) out = v->valueint;
}

void read_string(cJSON* root, const char* key, std::string& out) {
  cJSON* v = cJSON_GetObjectItemCaseSensitive(root, key);
  if (cJSON_IsString(v) && v->valuestring) out = v->valuestring;
}

}  // namespace

Config config_load(const std::string& path) {
  Config cfg;
  std::string text = read_file(path);
  if (text.empty()) return cfg;

  cJSON* root = cJSON_Parse(text.c_str());
  if (!root) {
    std::error_code ec;
    std::filesystem::copy_file(path, path + ".bak",
                               std::filesystem::copy_options::overwrite_existing, ec);
    return cfg;
  }

  read_string(root, "torboxApiKey", cfg.torboxApiKey);
  read_bool(root, "insecureTls", cfg.insecureTls);
  read_bool(root, "singleConnection", cfg.singleConnection);
  read_bool(root, "freezeUiWhileDownloading", cfg.freezeUiWhileDownloading);
  read_int(root, "parallelConnections", cfg.parallelConnections);
  read_bool(root, "serializeHttpSetup", cfg.serializeHttpSetup);

  cJSON_Delete(root);
  return cfg;
}

bool config_save(const Config& cfg, const std::string& path) {
  std::error_code ec;
  auto parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);

  cJSON* root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "torboxApiKey", cfg.torboxApiKey.c_str());
  cJSON_AddBoolToObject(root, "insecureTls", cfg.insecureTls);
  cJSON_AddBoolToObject(root, "singleConnection", cfg.singleConnection);
  cJSON_AddBoolToObject(root, "freezeUiWhileDownloading", cfg.freezeUiWhileDownloading);
  cJSON_AddNumberToObject(root, "parallelConnections", cfg.parallelConnections);
  cJSON_AddBoolToObject(root, "serializeHttpSetup", cfg.serializeHttpSetup);

  char* text = cJSON_Print(root);
  bool ok = text != nullptr;
  if (ok) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    ok = static_cast<bool>(f);
    if (ok) {
      f << text;
      ok = f.good();
    }
  }

  cJSON_free(text);
  cJSON_Delete(root);
  return ok;
}
