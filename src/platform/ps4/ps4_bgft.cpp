#include "core/bgft.hpp"

#include <dlfcn.h>
#include <orbis/AppInstUtil.h>
#include <orbis/Bgft.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/_types/sysmodule.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app_info.h"
#include "core/log.hpp"

// Exported by libSceBgft but missing from the SDK header.
extern "C" int32_t sceBgftServiceInit(OrbisBgftInitParams* params);
extern "C" int32_t sceBgftServiceDownloadRegisterTask(OrbisBgftDownloadParam* params,
                                                     OrbisBgftTaskId* taskId);

namespace {

constexpr size_t kBgftHeapSize = 0x100000;

bool g_initialized = false;
bool g_public_api = false;  // else the ServiceInt backend
void* g_heap = nullptr;
std::string g_init_error;

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

bool load_module(OrbisSysModuleInternal id, const char* name) {
  const uint32_t rv = sceSysmoduleLoadModuleInternal(id);
  app_log("bgft: load %s = %s", name, hex(static_cast<int>(rv)).c_str());
  return rv == 0;
}

using DebugRegisterFn = int32_t (*)(OrbisBgftDownloadParam*, OrbisBgftTaskId*);

// The debug entry point does not exist on every firmware; resolve it lazily.
DebugRegisterFn debug_register_fn() {
  static DebugRegisterFn fn = []() -> DebugRegisterFn {
    void* lib = dlopen("/system/common/lib/libSceBgft.sprx", RTLD_LAZY);
    if (!lib) return nullptr;
    return reinterpret_cast<DebugRegisterFn>(
        dlsym(lib, "sceBgftServiceIntDebugDownloadRegisterPkg"));
  }();
  return fn;
}

bool ensure_bgft_init() {
  if (g_initialized) return true;
  if (!g_init_error.empty()) return false;

  // Same module set and order as the working homebrew reference. Loading is
  // fail-soft: only BGFT (and UserService, for the user id) are needed to
  // register a task. Calling into a module that failed to load can hang the
  // process, so availability is tracked.
  const bool syscore = load_module(ORBIS_SYSMODULE_INTERNAL_SYSCORE, "syscore");
  const bool system_service =
      load_module(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE, "system service");
  const bool user_service = load_module(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE, "user service");
  const bool netctl = load_module(ORBIS_SYSMODULE_INTERNAL_NETCTL, "netctl");
  const bool net = load_module(ORBIS_SYSMODULE_INTERNAL_NET, "net");
  const bool http = load_module(ORBIS_SYSMODULE_INTERNAL_HTTP, "http");
  const bool ssl = load_module(ORBIS_SYSMODULE_INTERNAL_SSL, "ssl");
  const bool app_inst_util = load_module(ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL, "app inst util");
  const bool bgft = load_module(ORBIS_SYSMODULE_INTERNAL_BGFT, "bgft");
  const bool np_common = load_module(ORBIS_SYSMODULE_INTERNAL_NP_COMMON, "np common");
  (void)syscore; (void)system_service; (void)netctl; (void)net; (void)http; (void)ssl;
  (void)np_common;
  if (!bgft) {
    g_init_error = "BGFT system module is not available";
    return false;
  }
  if (!user_service) {
    g_init_error = "user service module is not available";
    return false;
  }

  int32_t rv = 0;
  if (app_inst_util) {
    rv = sceAppInstUtilInitialize();
    app_log("bgft: sceAppInstUtilInitialize %s", hex(rv).c_str());
    if (rv != 0) {
      app_log("bgft: continuing without AppInstUtil init");
      rv = 0;
    }
  } else {
    app_log("bgft: skipping AppInstUtil init (module unavailable)");
  }

  g_heap = std::malloc(kBgftHeapSize);
  if (!g_heap) {
    g_init_error = "out of memory for BGFT heap";
    return false;
  }
  std::memset(g_heap, 0, kBgftHeapSize);

  OrbisBgftInitParams params{};
  params.heap = g_heap;
  params.heapSize = kBgftHeapSize;

  // The app-facing API is tried first; the ServiceInt backend is the
  // fallback (different firmware generations gate them differently).
  rv = sceBgftServiceInit(&params);
  app_log("bgft: sceBgftServiceInit %s", hex(rv).c_str());
  if (rv == 0 || rv == 0x80990001) {
    g_public_api = true;
  } else {
    rv = sceBgftServiceIntInit(&params);
    app_log("bgft: sceBgftServiceIntInit %s", hex(rv).c_str());
    if (rv != 0 && rv != 0x80990001) {  // already initialized is fine
      std::free(g_heap);
      g_heap = nullptr;
      g_init_error = "BGFT init failed " + hex(rv);
      return false;
    }
    g_public_api = false;
  }
  app_log("bgft: backend=%s", g_public_api ? "public" : "serviceint");

  g_initialized = true;
  return true;
}

int32_t foreground_user() {
  int32_t uid = -1;
  const int32_t rv = sceUserServiceGetForegroundUser(&uid);
  app_log("bgft: foreground user rv=%s uid=%d", hex(rv).c_str(), uid);
  return rv == 0 ? uid : -1;
}

}  // namespace

BgftInstallFn make_platform_bgft() {
  return [](const std::string& pkgUrl, unsigned long pkgSize) -> BgftResult {
    if (!ensure_bgft_init()) return {false, 0, g_init_error};

    const int32_t uid = foreground_user();
    if (uid < 0) return {false, 0, "could not get the foreground user"};

    OrbisBgftDownloadParam params{};
    params.userId = uid;
    params.entitlementType = 5;
    params.id = app::kContentId;
    params.contentUrl = pkgUrl.c_str();
    params.contentName = app::kName;
    params.iconPath = "";
    params.packageType = "PS4GD";
    params.packageSubType = "";
    params.playgoScenarioId = "0";
    params.option = ORBIS_BGFT_TASK_OPT_DISABLE_CDN_QUERY_PARAM;
    params.packageSize = static_cast<uint32_t>(pkgSize);

    OrbisBgftTaskId task_id = -1;
    int32_t rv = g_public_api ? sceBgftServiceDownloadRegisterTask(&params, &task_id)
                              : sceBgftServiceIntDownloadRegisterTask(&params, &task_id);
    app_log("bgft: register %s task=%d", hex(rv).c_str(), static_cast<int>(task_id));
    if (rv != 0 && rv != 0x80990088) {  // 0x80990088: already installed
      if (DebugRegisterFn debug = debug_register_fn()) {
        OrbisBgftTaskId debug_task = -1;
        const int32_t debug_rv = debug(&params, &debug_task);
        app_log("bgft: debug register %s task=%d", hex(debug_rv).c_str(),
                static_cast<int>(debug_task));
        if (debug_rv == 0 && debug_task != -1) {
          rv = 0;
          task_id = debug_task;
        }
      }
    }
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    if (task_id == -1) return {false, 0, "BGFT returned no task id"};

    rv = g_public_api ? sceBgftServiceDownloadStartTask(task_id)
                      : sceBgftServiceIntDownloadStartTask(task_id);
    app_log("bgft: start %s", hex(rv).c_str());
    if (rv != 0) {
      sceBgftServiceIntDownloadUnregisterTask(task_id);
      return {false, rv, bgft_error_message(rv)};
    }

    return {true, 0, "install started"};
  };
}
