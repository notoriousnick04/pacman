#pragma once
#include <string>

struct Version {
  int major = 0;
  int minor = 0;
  int patch = 0;
};

// Accepts "1.2.3", "v1.2.3", "1.2" and ignores a "-suffix"/"+suffix".
bool parse_version(const std::string& text, Version& out);

int compare_version(const Version& a, const Version& b);  // -1, 0, 1

std::string version_to_string(const Version& v);
