#include "install.hpp"

#include <dlfcn.h>
#include <sys/mman.h>

#include <cstdio>
#include <cstring>

// ABI copied from DPI's payload (marcussacana/DirectPackageInstaller, GPL-3).
namespace {

struct BgftInitParams {
  void* heap;
  unsigned long size;
};

constexpr int kBgftTaskOptDisableCdnQueryParam = 0x10000;

struct BgftDownloadParam {
  int user_id;
  int entitlement_type;
  const char* id;
  const char* content_url;
  const char* content_ex_url;
  const char* content_name;
  const char* icon_path;
  const char* sku_id;
  int option;
  const char* playgo_scenario_id;
  const char* release_date;
  const char* package_type;
  const char* package_sub_type;
  unsigned long package_size;
};

struct BgftDownloadParamEx {
  BgftDownloadParam params;
  unsigned slot;
};

using InitFn = int (*)(BgftInitParams*);
using RegisterExFn = int (*)(BgftDownloadParamEx*, int*);
using StartFn = int (*)(int);
using GetTitleIdFn = int (*)(const char*, char*, int*);
using AppInstInitFn = int (*)();
using GetUserFn = int (*)(int*);
using GetInitialUserFn = int (*)(int*);

bool g_ready = false;
std::string g_error;
RegisterExFn g_register = nullptr;
StartFn g_start = nullptr;
GetTitleIdFn g_title_from_pkg = nullptr;
GetUserFn g_get_user = nullptr;
GetInitialUserFn g_get_initial_user = nullptr;

std::string hex(int code) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(code));
  return buf;
}

bool ensure_ready() {
  if (g_ready) return true;
  if (!g_error.empty()) return false;

  void* user = dlopen("/system/common/lib/libSceUserService.sprx", 0);
  void* appinst = dlopen("/system/common/lib/libSceAppInstUtil.sprx", 0);
  void* bgft = dlopen("/system/common/lib/libSceBgft.sprx", 0);
  if (!user || !appinst || !bgft) {
    g_error = "could not open the system install libraries";
    return false;
  }

  g_get_user = reinterpret_cast<GetUserFn>(dlsym(user, "sceUserServiceGetForegroundUser"));
  g_get_initial_user =
      reinterpret_cast<GetInitialUserFn>(dlsym(user, "sceUserServiceGetInitialUser"));
  AppInstInitFn appinst_init =
      reinterpret_cast<AppInstInitFn>(dlsym(appinst, "sceAppInstUtilInitialize"));
  g_title_from_pkg =
      reinterpret_cast<GetTitleIdFn>(dlsym(appinst, "sceAppInstUtilGetTitleIdFromPkg"));
  InitFn bgft_init = reinterpret_cast<InitFn>(dlsym(bgft, "sceBgftServiceIntInit"));
  g_register =
      reinterpret_cast<RegisterExFn>(dlsym(bgft, "sceBgftServiceIntDownloadRegisterTaskByStorageEx"));
  g_start = reinterpret_cast<StartFn>(dlsym(bgft, "sceBgftServiceDownloadStartTask"));
  if (!g_get_user || !appinst_init || !g_title_from_pkg || !bgft_init || !g_register ||
      !g_start) {
    g_error = "the system install libraries are missing functions";
    return false;
  }

  int rv = appinst_init();
  if (rv != 0 && rv != 0x80020002) {  // already initialized is fine
    g_error = "AppInstUtil init " + hex(rv);
    return false;
  }

  void* heap = mmap(nullptr, 0x100000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
                    -1, 0);
  if (heap == MAP_FAILED) {
    g_error = "no memory for the BGFT heap";
    return false;
  }
  BgftInitParams params{heap, 0x100000};
  rv = bgft_init(&params);
  if (rv != 0 && rv != 0x80990001) {  // already initialized is fine
    g_error = "BGFT init " + hex(rv);
    return false;
  }

  g_ready = true;
  return true;
}

}  // namespace

bool install_package(const std::string& path, std::string& detail) {
  if (!ensure_ready()) {
    detail = g_error;
    return false;
  }

  char title_id[16] = {};
  int is_app = 0;
  int rv = g_title_from_pkg(path.c_str(), title_id, &is_app);
  if (rv != 0) {
    detail = "title id lookup " + hex(rv);
    return false;
  }

  int user_id = -1;
  rv = g_get_user(&user_id);
  if (rv != 0 || user_id < 0) {
    rv = g_get_initial_user ? g_get_initial_user(&user_id) : rv;
  }
  if (rv != 0 || user_id < 0) {
    detail = "no user to install for";
    return false;
  }

  // The BGFT service sees the global VFS: /data is /user/data for it.
  const std::string url = path.rfind("/data/", 0) == 0 ? "/user" + path : path;

  BgftDownloadParamEx params{};
  params.params.user_id = user_id;
  params.params.entitlement_type = 5;
  params.params.id = "";
  params.params.content_url = url.c_str();
  params.params.content_name = title_id;
  params.params.icon_path = "";
  params.params.playgo_scenario_id = "0";
  params.params.option = kBgftTaskOptDisableCdnQueryParam;
  params.params.package_type = "PS4GD";
  params.params.package_sub_type = "";
  params.slot = 0;

  int task = -1;
  rv = g_register(&params, &task);
  if (rv != 0) {
    detail = "register " + hex(rv);
    return false;
  }
  rv = g_start(task);
  if (rv != 0) {
    detail = "start " + hex(rv);
    return false;
  }

  detail = "task " + std::to_string(task) + " started";
  return true;
}
