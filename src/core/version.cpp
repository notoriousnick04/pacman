#include "core/version.hpp"

#include <cctype>

bool parse_version(const std::string& text, Version& out) {
  size_t i = 0;
  if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) i = 1;

  int parts[3] = {0, 0, 0};
  int n = 0;
  while (i < text.size() && n < 3) {
    if (!std::isdigit(static_cast<unsigned char>(text[i]))) return false;
    long value = 0;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
      value = value * 10 + (text[i] - '0');
      if (value > 1000000) return false;
      ++i;
    }
    parts[n++] = static_cast<int>(value);
    if (i < text.size() && text[i] == '.') {
      ++i;
      continue;
    }
    break;
  }

  if (n == 0) return false;
  if (i < text.size() && text[i] != '-' && text[i] != '+') return false;

  out = {parts[0], parts[1], parts[2]};
  return true;
}

int compare_version(const Version& a, const Version& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  return 0;
}

std::string version_to_string(const Version& v) {
  return std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch);
}
