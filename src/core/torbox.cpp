#include "core/torbox.hpp"

#include <cctype>

#include "cJSON.h"
#include "core/web_form.hpp"

// Response schema pinned from https://api.torbox.app/openapi.json (2026-12-16):
//  createwebdownload -> data.webdownload_id (int64)
//  mylist            -> data: array|object of {id, name, download_state,
//                       download_finished, download_present,
//                       files: [{id, name, size}]}
//  requestdl         -> data: string (CDN URL)
// Envelope: {success: bool, error: string|null, detail: string, data: ...}

namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

cJSON* find_key(cJSON* node, const char* key) {
  if (!node) return nullptr;
  if (cJSON_IsObject(node)) {
    if (cJSON* item = cJSON_GetObjectItemCaseSensitive(node, key)) return item;
    for (cJSON* child = node->child; child; child = child->next) {
      if (cJSON* found = find_key(child, key)) return found;
    }
  } else if (cJSON_IsArray(node)) {
    for (cJSON* child = node->child; child; child = child->next) {
      if (cJSON* found = find_key(child, key)) return found;
    }
  }
  return nullptr;
}

bool envelope_ok(cJSON* root, std::string& error) {
  cJSON* success = cJSON_GetObjectItemCaseSensitive(root, "success");
  if (cJSON_IsBool(success) && !cJSON_IsTrue(success)) {
    std::string message;
    if (cJSON* detail = cJSON_GetObjectItemCaseSensitive(root, "detail");
        cJSON_IsString(detail) && detail->valuestring[0]) {
      message = detail->valuestring;
    }
    if (cJSON* err = cJSON_GetObjectItemCaseSensitive(root, "error"); cJSON_IsString(err)) {
      if (!message.empty()) message += ": ";
      message += err->valuestring;
    }
    error = message.empty() ? "TorBox request failed" : message;
    return false;
  }
  return true;
}

}  // namespace

const char* torbox_base() { return "https://api.torbox.app/v1/api"; }

std::string torbox_create_body(const std::string& link, const std::string& password) {
  std::string body = "link=" + urlencode(link);
  if (!password.empty()) body += "&password=" + urlencode(password);
  return body;
}

bool torbox_parse_create(const std::string& json, long& web_id, std::string& error) {
  cJSON* root = cJSON_Parse(json.c_str());
  if (!root) {
    error = "invalid TorBox response";
    return false;
  }
  bool ok = envelope_ok(root, error);
  if (ok) {
    cJSON* id = find_key(cJSON_GetObjectItemCaseSensitive(root, "data"), "webdownload_id");
    if (cJSON_IsNumber(id)) {
      web_id = static_cast<long>(id->valuedouble);
    } else {
      error = "TorBox returned no download id";
      ok = false;
    }
  }
  cJSON_Delete(root);
  return ok;
}

bool torbox_parse_mylist(const std::string& json, long web_id, TorBoxList& out,
                         std::string& error) {
  cJSON* root = cJSON_Parse(json.c_str());
  if (!root) {
    error = "invalid TorBox response";
    return false;
  }

  bool ok = envelope_ok(root, error);
  cJSON* item = nullptr;
  cJSON* data = cJSON_GetObjectItemCaseSensitive(root, "data");
  if (ok && data) {
    if (cJSON_IsArray(data)) {
      for (cJSON* child = data->child; child; child = child->next) {
        cJSON* id = cJSON_GetObjectItemCaseSensitive(child, "id");
        if (cJSON_IsNumber(id) && static_cast<long>(id->valuedouble) == web_id) {
          item = child;
          break;
        }
      }
    } else if (cJSON_IsObject(data)) {
      cJSON* id = cJSON_GetObjectItemCaseSensitive(data, "id");
      if (cJSON_IsNumber(id) && static_cast<long>(id->valuedouble) == web_id) item = data;
    }
  }
  if (ok && !item) {
    error = "web download not found";
    ok = false;
  }

  if (ok) {
    out = TorBoxList{};
    if (cJSON* state = cJSON_GetObjectItemCaseSensitive(item, "download_state");
        cJSON_IsString(state)) {
      out.state = state->valuestring;
    }
    if (cJSON* finished = cJSON_GetObjectItemCaseSensitive(item, "download_finished");
        cJSON_IsBool(finished)) {
      out.finished = cJSON_IsTrue(finished) != 0;
    }
    if (cJSON* present = cJSON_GetObjectItemCaseSensitive(item, "download_present");
        cJSON_IsBool(present)) {
      out.present = cJSON_IsTrue(present) != 0;
    }
    if (cJSON* files = cJSON_GetObjectItemCaseSensitive(item, "files"); cJSON_IsArray(files)) {
      for (cJSON* f = files->child; f; f = f->next) {
        TorBoxFile file;
        if (cJSON* id = cJSON_GetObjectItemCaseSensitive(f, "id"); cJSON_IsNumber(id)) {
          file.id = static_cast<long>(id->valuedouble);
        }
        if (cJSON* name = cJSON_GetObjectItemCaseSensitive(f, "name"); cJSON_IsString(name)) {
          file.name = name->valuestring;
        }
        if (cJSON* size = cJSON_GetObjectItemCaseSensitive(f, "size"); cJSON_IsNumber(size)) {
          file.size = static_cast<unsigned long>(size->valuedouble);
        }
        out.files.push_back(file);
        out.total_size += file.size;
      }
    }
  }

  cJSON_Delete(root);
  return ok;
}

bool torbox_parse_requestdl(const std::string& json, std::string& url, std::string& error) {
  cJSON* root = cJSON_Parse(json.c_str());
  if (!root) {
    error = "invalid TorBox response";
    return false;
  }
  bool ok = envelope_ok(root, error);
  if (ok) {
    cJSON* data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (cJSON_IsString(data)) {
      url = data->valuestring;
    } else {
      error = "TorBox returned no download link";
      ok = false;
    }
  }
  cJSON_Delete(root);
  return ok;
}

bool torbox_files_ready(const TorBoxList& list) {
  if (list.files.empty()) return false;
  if (list.finished || list.present) return true;
  const std::string state = lower(list.state);
  return state.find("complete") != std::string::npos ||
         state.find("finish") != std::string::npos ||
         state.find("uploaded") != std::string::npos;
}
