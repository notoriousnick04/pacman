#include "core/bgft.hpp"

#include <dlfcn.h>
#include <orbis/AppInstUtil.h>
#include <orbis/Bgft.h>
#include <orbis/UserService.h>
#include <orbis/_types/user.h>
#include <sys/mman.h>

#include <cstdio>

#include "app_info.h"

namespace {

constexpr size_t kBgftHeapSize = 0x100000;

bool g_initialized = false;
void* g_heap = nullptr;
int32_t g_user_id = 0;
std::string g_init_error;

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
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

  int32_t rv = sceAppInstUtilInitialize();
  if (rv != 0) {
    g_init_error = "AppInstUtil init failed " + hex(rv);
    return false;
  }

  if (sceUserServiceInitialize(nullptr) != 0 ||
      sceUserServiceGetForegroundUser(&g_user_id) != 0 || g_user_id == 0) {
    g_init_error = "could not get the foreground user";
    return false;
  }
  sceUserServiceTerminate();

  g_heap = mmap(nullptr, kBgftHeapSize, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (g_heap == MAP_FAILED) {
    g_init_error = "mmap for BGFT heap failed";
    return false;
  }

  OrbisBgftInitParams params{};
  params.heap = g_heap;
  params.heapSize = kBgftHeapSize;
  rv = sceBgftServiceIntInit(&params);
  if (rv != 0 && rv != 0x80990001) {  // already initialized is fine
    munmap(g_heap, kBgftHeapSize);
    g_heap = nullptr;
    g_init_error = "BGFT init failed " + hex(rv);
    return false;
  }

  g_initialized = true;
  return true;
}

}  // namespace

BgftInstallFn make_platform_bgft() {
  return [](const std::string& pkgUrl, unsigned long pkgSize) -> BgftResult {
    if (!ensure_bgft_init()) return {false, 0, g_init_error};

    OrbisBgftDownloadParam params{};
    params.userId = g_user_id;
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
    int32_t rv = sceBgftServiceIntDownloadRegisterTask(&params, &task_id);
    if (rv != 0 && rv != 0x80990088) {  // 0x80990088: already installed
      if (DebugRegisterFn debug = debug_register_fn()) {
        OrbisBgftTaskId debug_task = -1;
        if (debug(&params, &debug_task) == 0 && debug_task != -1) {
          task_id = debug_task;
          rv = 0;
        }
      }
    }
    if (rv != 0) return {false, rv, bgft_error_message(rv)};
    if (task_id == -1) return {false, 0, "BGFT returned no task id"};

    rv = sceBgftServiceIntDownloadStartTask(task_id);
    if (rv != 0) {
      sceBgftServiceIntDownloadUnregisterTask(task_id);
      return {false, rv, bgft_error_message(rv)};
    }

    return {true, 0, "install started"};
  };
}
