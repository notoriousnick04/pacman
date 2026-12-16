#pragma once
#include <functional>
#include <string>

struct BgftResult {
  bool ok = false;
  int code = 0;
  std::string message;
};

// Starts a system install task for the PKG at pkgUrl.
using BgftInstallFn = std::function<BgftResult(const std::string& pkgUrl, unsigned long pkgSize)>;

// Human-readable message for a BGFT error code.
std::string bgft_error_message(int code);

BgftInstallFn make_platform_bgft();
