#include "install.h"

#include <file.h>

// Resolved from the host process at load time (libkernel exports them).
extern int sceSysmoduleLoadModuleInternal(unsigned id);
extern int sceKernelGetModuleList(int* modules, unsigned capacity, unsigned long* count);
extern int sceKernelDlsym(int handle, const char* name, void** symbol);

// Breadcrumb writer from main.c: names the call that hangs.
void worker_stage(const char* name);

// Internal sysmodule ids.
#define SYS_USER_SERVICE 0x80000011u
#define SYS_APP_INST_UTIL 0x80000014u
#define SYS_BGFT 0x8000002Au

// ABI copied from DPI's payload (marcussacana/DirectPackageInstaller, GPL-3).
typedef struct { void* heap; unsigned long size; } BgftInitParams;

typedef struct {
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
} BgftDownloadParam;

typedef struct { BgftDownloadParam params; unsigned slot; } BgftDownloadParamEx;

typedef int (*InitFn)(BgftInitParams*);
typedef int (*RegisterExFn)(BgftDownloadParamEx*, int*);
typedef int (*StartFn)(int);
typedef int (*GetTitleIdFn)(const char*, char*, int*);
typedef int (*AppInstInitFn)(void);
typedef int (*GetUserFn)(int*);

static unsigned char g_bgft_heap[1024 * 1024];
static int g_state;  // 0 untried, 1 ready, -1 failed
static char g_error[128];

static RegisterExFn g_register;
static StartFn g_start;
static GetTitleIdFn g_title_from_pkg;
static GetUserFn g_get_user;

static void copy_text(char* dst, const char* src, int max) {
  int i = 0;
  for (; src[i] && i < max - 1; ++i) dst[i] = src[i];
  dst[i] = 0;
}

static void append_hex(char* detail, int detail_size, const char* prefix, unsigned code) {
  char hex[16];
  const char digits[] = "0123456789ABCDEF";
  hex[0] = '0'; hex[1] = 'x';
  for (int i = 0; i < 8; ++i) hex[2 + i] = digits[(code >> (28 - 4 * i)) & 0xF];
  hex[10] = 0;
  char text[96];
  int n = 0;
  while (prefix[n] && n < 80) { text[n] = prefix[n]; ++n; }
  for (int i = 0; i < 11 && n < 90; ++i) text[n++] = hex[i];
  text[n] = 0;
  copy_text(detail, text, detail_size);
}

static void* find_symbol(const char* name) {
  int modules[256];
  unsigned long count = 0;
  if (sceKernelGetModuleList(modules, 256, &count) < 0) return NULL;
  for (unsigned long i = 0; i < count && i < 256; ++i) {
    void* symbol = NULL;
    if (sceKernelDlsym(modules[i], name, &symbol) == 0 && symbol) return symbol;
  }
  return NULL;
}

static void missing(char* detail, int detail_size, const char* name) {
  char text[96];
  int n = 0;
  const char* prefix = "missing ";
  while (prefix[n]) { text[n] = prefix[n]; ++n; }
  for (int i = 0; name[i] && n < 90; ++i) text[n++] = name[i];
  text[n] = 0;
  copy_text(detail, text, detail_size);
}

static int ensure_ready(void) {
  if (g_state == 1) return 1;
  if (g_state == -1) return 0;

  // dlopen deadlocks in a payload; load by sysmodule id instead.
  worker_stage("mod-user");
  sceSysmoduleLoadModuleInternal(SYS_USER_SERVICE);
  worker_stage("mod-appinst");
  sceSysmoduleLoadModuleInternal(SYS_APP_INST_UTIL);
  worker_stage("mod-bgft");
  sceSysmoduleLoadModuleInternal(SYS_BGFT);
  worker_stage("mod-done");

  g_get_user = (GetUserFn)find_symbol("sceUserServiceGetForegroundUser");
  AppInstInitFn appinst_init = (AppInstInitFn)find_symbol("sceAppInstUtilInitialize");
  g_title_from_pkg = (GetTitleIdFn)find_symbol("sceAppInstUtilGetTitleIdFromPkg");
  InitFn bgft_init = (InitFn)find_symbol("sceBgftServiceIntInit");
  g_register = (RegisterExFn)find_symbol("sceBgftServiceIntDownloadRegisterTaskByStorageEx");
  g_start = (StartFn)find_symbol("sceBgftServiceDownloadStartTask");
  worker_stage("sym-done");

  if (!g_get_user) { copy_text(g_error, "missing user service", sizeof(g_error)); g_state = -1; return 0; }
  if (!appinst_init || !g_title_from_pkg) { copy_text(g_error, "missing app inst util", sizeof(g_error)); g_state = -1; return 0; }
  if (!bgft_init || !g_register || !g_start) { copy_text(g_error, "missing bgft", sizeof(g_error)); g_state = -1; return 0; }

  worker_stage("appinst-init");
  int rv = appinst_init();
  if (rv != 0 && rv != 0x80020002) {  // already initialized is fine
    append_hex(g_error, sizeof(g_error), "AppInstUtil init ", (unsigned)rv);
    g_state = -1;
    return 0;
  }

  worker_stage("bgft-init");
  BgftInitParams params = {g_bgft_heap, sizeof(g_bgft_heap)};
  rv = bgft_init(&params);
  if (rv != 0 && rv != 0x80990001) {  // already initialized is fine
    append_hex(g_error, sizeof(g_error), "BGFT init ", (unsigned)rv);
    g_state = -1;
    return 0;
  }

  g_state = 1;
  return 1;
}

int install_package(const char* path, char* detail, int detail_size) {
  if (!ensure_ready()) {
    copy_text(detail, g_error, detail_size);
    return 0;
  }

  worker_stage("title-id");
  char title_id[16];
  int is_app = 0;
  int rv = g_title_from_pkg(path, title_id, &is_app);
  if (rv != 0) {
    append_hex(detail, detail_size, "title id lookup ", (unsigned)rv);
    return 0;
  }

  worker_stage("user");
  int user_id = -1;
  rv = g_get_user(&user_id);
  if (rv != 0 || user_id < 0) {
    copy_text(detail, "no user to install for", detail_size);
    return 0;
  }

  unsigned long size = 0;
  struct stat st;
  if (stat(path, &st) == 0) size = (unsigned long)st.st_size;

  // BGFT sees the global VFS: /data is /user/data for it.
  char url[512];
  int n = 0;
  const char* user_data = "/user";
  while (user_data[n]) { url[n] = user_data[n]; ++n; }
  for (int i = 0; path[i] && n < 500; ++i) url[n++] = path[i];
  url[n] = 0;

  BgftDownloadParamEx params;
  unsigned char* raw = (unsigned char*)&params;
  for (unsigned i = 0; i < sizeof(params); ++i) raw[i] = 0;
  params.params.user_id = user_id;
  params.params.entitlement_type = 5;
  params.params.id = "";
  params.params.content_url = url;
  params.params.content_name = title_id;
  params.params.icon_path = "";
  params.params.playgo_scenario_id = "0";
  params.params.option = 0x10000;  // disable CDN query param
  params.params.package_type = "PS4GD";
  params.params.package_sub_type = "";
  params.params.package_size = size;
  params.slot = 0;

  worker_stage("register");
  int task = -1;
  rv = g_register(&params, &task);
  if (rv != 0) {
    append_hex(detail, detail_size, "register ", (unsigned)rv);
    return 0;
  }
  worker_stage("start");
  rv = g_start(task);
  if (rv != 0) {
    append_hex(detail, detail_size, "start ", (unsigned)rv);
    return 0;
  }

  char ok[48];
  int k = 0;
  const char* prefix = "task started ";
  while (prefix[k]) { ok[k] = prefix[k]; ++k; }
  if (task == 0) { ok[k++] = '0'; }
  else { char tmp[12]; int t = 0; int v = task; while (v) { tmp[t++] = (char)('0' + v % 10); v /= 10; } while (t) ok[k++] = tmp[--t]; }
  ok[k] = 0;
  copy_text(detail, ok, detail_size);
  return 1;
}
