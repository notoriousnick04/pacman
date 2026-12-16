#include "core/bgft.hpp"

#include <orbis/AppInstUtil.h>
#include <orbis/Bgft.h>
#include <orbis/UserService.h>
#include <orbis/_types/user.h>
#include <sys/mman.h>

#include "app_info.h"

namespace {

constexpr size_t kBgftHeapSize = 0x100000;

bool g_initialized = false;
void* g_heap = nullptr;
int32_t g_userId = 0;

bool ensure_bgft_init() {
  if (g_initialized) return true;

  if (sceAppInstUtilInitialize() != 0) return false;

  if (sceUserServiceInitialize(nullptr) == 0) {
    sceUserServiceGetForegroundUser(&g_userId);
    sceUserServiceTerminate();
  }

  g_heap = mmap(nullptr, kBgftHeapSize, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (g_heap == MAP_FAILED) return false;

  OrbisBgftInitParams params{};
  params.heap = g_heap;
  params.heapSize = kBgftHeapSize;
  int32_t rv = sceBgftServiceIntInit(&params);
  if (rv != 0 && rv != 0x80990001) return false;  // already initialized is fine

  g_initialized = true;
  return true;
}

}  // namespace

BgftInstallFn make_platform_bgft() {
  return [](const std::string& pkgUrl, unsigned long pkgSize) -> BgftResult {
    if (!ensure_bgft_init()) return {false, 0, "BGFT initialization failed"};

    OrbisBgftDownloadParam params{};
    params.userId = g_userId;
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

    int32_t taskId = -1;
    int32_t rv = sceBgftServiceIntDownloadRegisterTask(&params, &taskId);
    if (rv != 0) {
      // Debug entry point exists on some setups; harmless if it fails.
      rv = sceBgftServiceIntDebugDownloadRegisterPkg(&params, &taskId);
    }
    if (rv != 0) return {false, rv, bgft_error_message(rv)};

    rv = sceBgftServiceIntDownloadStartTask(taskId);
    if (rv != 0) return {false, rv, bgft_error_message(rv)};

    return {true, 0, "install started"};
  };
}
