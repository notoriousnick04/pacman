#pragma once
#include <map>
#include <string>

struct HttpRequestHead {
  std::string method;
  std::string path;
  std::map<std::string, std::string> headers;  // keys lower-case
};

bool parse_request_head(const std::string& raw, HttpRequestHead& out);

std::map<std::string, std::string> parse_urlencoded(const std::string& body);
std::string urlencode(const std::string& value);
std::string html_escape(const std::string& value);
