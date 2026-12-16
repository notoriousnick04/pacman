#include "core/bgft.hpp"

#include <orbis/Sysmodule.h>
#include <orbis/_types/sysmodule.h>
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
using JailbreakFn = int (*)();

InitFn g_init = nullptr;
NativeInstallPkgFn g_install_pkg = nullptr;
bool g_ready = false;
std::string g_error;

// Elevates the process with the same jailbreak helper ps4-ipi ships in
// sce_module. Required before the install service can be loaded.
bool elevate_process() {
  static int state = 0;  // 0 untried, 1 ok, -1 failed
  if (state != 0) return state > 0;
  state = -1;

  const int32_t bgft = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_BGFT);
  app_log("install: load bgft module = %s", hex(bgft).c_str());

  const int32_t handle = sceKernelLoadStartModule("/app0/sce_module/libjbc.sprx", 0,
                                                  nullptr, 0, nullptr, nullptr);
  app_log("install: load libjbc.sprx = %s", hex(handle).c_str());
  if (handle < 0) return false;

  void* sym = nullptr;
  if (sceKernelDlsym(handle, "Jailbreak", &sym) != 0 || !sym) {
    app_log("install: Jailbreak symbol not found");
    return false;
  }
  const int rv = reinterpret_cast<JailbreakFn>(sym)();
  app_log("install: Jailbreak() = %d", rv);
  if (rv != 0) return false;

  state = 1;
  return true;
}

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

  if (!elevate_process()) {
    g_error = "could not elevate the process for installation";
    return false;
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

InstallPkgFn make_platform_install_pkg() {
  return [](const std::string& pkgPath) -> BgftResult {
    if (!ensure_appinst()) return {false, 0, g_error};

    const int32_t rv = g_install_pkg(pkgPath.c_str(), nullptr);
    app_log("install: sceAppInstUtilAppInstallPkg %s", hex(rv).c_str());
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    return {true, 0, "install started"};
  };
}
