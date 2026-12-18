#pragma once
#include <string>
#include <vector>

struct TorBoxFile {
  long id = 0;
  std::string name;
  unsigned long size = 0;
};

struct TorBoxList {
  std::string state;
  bool finished = false;
  bool present = false;
  std::vector<TorBoxFile> files;
  unsigned long total_size = 0;
};

const char* torbox_base();  // "https://api.torbox.app/v1/api"

// Form body for POST /webdl/createwebdownload.
std::string torbox_create_body(const std::string& link, const std::string& password = "");

bool torbox_parse_create(const std::string& json, long& web_id, std::string& error);
bool torbox_parse_mylist(const std::string& json, long web_id, TorBoxList& out,
                         std::string& error);
bool torbox_parse_requestdl(const std::string& json, std::string& url, std::string& error);

bool torbox_files_ready(const TorBoxList& list);
