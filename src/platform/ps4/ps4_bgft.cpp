#include "core/bgft.hpp"

#include <orbis/libkernel.h>

#include <cstdio>

#include "core/log.hpp"

namespace {

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

using InitFn = int32_t (*)();
using NativeInstallPkgFn = int32_t (*)(const char*, void*);

InitFn g_init = nullptr;
NativeInstallPkgFn g_install_pkg = nullptr;
bool g_ready = false;
std::string g_error;

bool ensure_appinst() {
  if (g_ready) return true;
  if (!g_error.empty()) return false;

  // Loaded by path at run time: the sysmodule-by-id route fails on this
  // firmware (0x80020008), and a missing import would kill the app at start.
  const int32_t handle = sceKernelLoadStartModule(
      "/system/common/lib/libSceAppInstUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
  app_log("install: load libSceAppInstUtil.sprx = %s", hex(handle).c_str());
  if (handle < 0) {
    g_error = "could not load the install service (" + hex(handle) + ")";
    return false;
  }

  void* sym = nullptr;
  if (sceKernelDlsym(handle, "sceAppInstUtilInitialize", &sym) == 0 && sym) {
    g_init = reinterpret_cast<InitFn>(sym);
  }
  sym = nullptr;
  if (sceKernelDlsym(handle, "sceAppInstUtilAppInstallPkg", &sym) == 0 && sym) {
    g_install_pkg = reinterpret_cast<NativeInstallPkgFn>(sym);
  }
  if (!g_init || !g_install_pkg) {
    g_error = "the install service is missing functions";
    return false;
  }

  const int32_t rv = g_init();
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

    const int32_t rv = g_install_pkg(pkgPath.c_str(), nullptr);
    app_log("install: sceAppInstUtilAppInstallPkg %s", hex(rv).c_str());
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    return {true, 0, "install started"};
  };
}
