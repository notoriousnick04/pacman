#include "core/bgft.hpp"

#include <orbis/AppInstUtil.h>

#include <cstdio>

#include "core/log.hpp"

namespace {

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

bool g_ready = false;
std::string g_error;

bool ensure_appinst() {
  if (g_ready) return true;
  if (!g_error.empty()) return false;

  // Linked import: the ELF loader binds these to the console's install
  // service at app start (loading the module by hand fails on this firmware).
  const int32_t rv = sceAppInstUtilInitialize();
  app_log("install: sceAppInstUtilInitialize %s", hex(rv).c_str());
  if (rv != 0 && rv != 0x80020002) {  // 0x80020002: already initialized
    g_error = "install service init failed " + hex(rv);
    return false;
  }

  g_ready = true;
  return true;
}

}  // namespace

InstallPkgFn make_platform_install_pkg() {
  return [](const std::string& pkgPath) -> BgftResult {
    if (!ensure_appinst()) return {false, 0, g_error};

    const int32_t rv = sceAppInstUtilAppInstallPkg(pkgPath.c_str(), nullptr);
    app_log("install: sceAppInstUtilAppInstallPkg %s", hex(rv).c_str());
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    return {true, 0, "install started"};
  };
}
