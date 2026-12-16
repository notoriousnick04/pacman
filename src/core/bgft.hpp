#pragma once
#include <functional>
#include <string>

struct BgftResult {
  bool ok = false;
  int code = 0;
  std::string message;
};

// Human-readable message for a BGFT/AppInstUtil error code.
std::string bgft_error_message(int code);

// Installs an already-downloaded PKG file through the console's install
// service. Returns ok once the install task has started.
using InstallPkgFn = std::function<BgftResult(const std::string& pkgPath)>;
InstallPkgFn make_platform_install_pkg();

// Initializes the install service early (main thread, app startup).
void install_prewarm();
