#include "core/bgft.hpp"

#include <orbis/AppInstUtil.h>
#include <orbis/libkernel.h>

#include <cstdio>
#include <vector>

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

// The install service library lives in different places depending on the
// firmware and the caller's sandbox; try every plausible path.
int32_t load_appinst() {
  std::vector<std::string> candidates = {
      "/system/common/lib/libSceAppInstUtil.sprx",
      "/system/priv/lib/libSceAppInstUtil.sprx",
      "/system/common/lib/libSceAppInstUtil.prx",
      "/system/priv/lib/libSceAppInstUtil.prx",
  };
  const char* word = sceKernelGetFsSandboxRandomWord();
  app_log("install: sandbox word '%s'", word ? word : "");
  if (word && *word) {
    candidates.push_back(std::string("/") + word + "/common/lib/libSceAppInstUtil.sprx");
    candidates.push_back(std::string("/") + word + "/priv/lib/libSceAppInstUtil.sprx");
  }

  for (const std::string& path : candidates) {
    const int32_t handle =
        sceKernelLoadStartModule(path.c_str(), 0, nullptr, 0, nullptr, nullptr);
    app_log("install: load %s = %s", path.c_str(), hex(handle).c_str());
    if (handle >= 0) return handle;
  }
  return -1;
}

bool ensure_appinst() {
  if (g_ready) return true;
  if (!g_error.empty()) return false;

  // The linked import is the app-facing route; it only works when called
  // early on the main thread, which install_prewarm() does.
  const int32_t linked = sceAppInstUtilInitialize();
  app_log("install: linked sceAppInstUtilInitialize %s", hex(linked).c_str());
  if (linked == 0 || linked == 0x80020002) {
    g_ready = true;
    return true;
  }

  const int32_t handle = load_appinst();
  if (handle < 0) {
    g_error = "could not load the install service";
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

void install_prewarm() { ensure_appinst(); }

InstallPkgFn make_platform_install_pkg() {
  return [](const std::string& pkgPath) -> BgftResult {
    if (!ensure_appinst()) return {false, 0, g_error};

    const int32_t rv = g_install_pkg ? g_install_pkg(pkgPath.c_str(), nullptr)
                                    : sceAppInstUtilAppInstallPkg(pkgPath.c_str(), nullptr);
    app_log("install: sceAppInstUtilAppInstallPkg %s", hex(rv).c_str());
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    return {true, 0, "install started"};
  };
}
