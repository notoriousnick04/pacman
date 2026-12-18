// Pacman worker: a payload that runs as a thread inside the jailbroken target
// process GoldHEN launches it into. Freestanding: only the libPS4 syscall
// wrappers (and the host process's dlopen/dlsym) are used.
#include <file.h>
#include <kernel.h>

#include "install.h"

#define WORKER_DIR "/data/pacman/worker"
#define INBOX_DIR "/data/pacman/worker/inbox"
#define RESULTS_DIR "/data/pacman/worker/results"
#define HEARTBEAT_PATH "/data/pacman/worker/heartbeat"
#define STAGE_PATH "/data/pacman/worker/stage"

static char g_line[1024];
static char g_path[160];
static char g_detail[256];

static int str_len(const char* s) {
  int n = 0;
  while (s[n]) ++n;
  return n;
}

static int str_cmp(const char* a, const char* b) {
  while (*a && *a == *b) { ++a; ++b; }
  return (unsigned char)*a - (unsigned char)*b;
}

static int str_ncmp(const char* a, const char* b, int n) {
  for (int i = 0; i < n; ++i) {
    if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    if (!a[i]) return 0;
  }
  return 0;
}

static char* str_cat(char* dst, const char* src) {
  while (*dst) ++dst;
  while (*src) *dst++ = *src++;
  *dst = 0;
  return dst;
}

static char* uint_to_str(char* dst, unsigned value) {
  char digits[12];
  int n = 0;
  do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
  while (n) *dst++ = digits[--n];
  *dst = 0;
  return dst;
}

static void write_all(int fd, const char* text, int len) {
  while (len > 0) {
    const int n = write(fd, text, len);
    if (n <= 0) break;
    text += n;
    len -= n;
  }
}

static void write_file(const char* path, const char* text) {
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
  if (fd < 0) return;
  write_all(fd, text, str_len(text));
  close(fd);
}

static int read_file(const char* path, char* out, int max) {
  const int fd = open(path, O_RDONLY, 0);
  if (fd < 0) return -1;
  int total = 0;
  for (;;) {
    const int n = read(fd, out + total, max - 1 - total);
    if (n <= 0) break;
    total += n;
    if (total >= max - 1) break;
  }
  out[total] = 0;
  close(fd);
  return total;
}

static int str_to_int(const char* text) {
  int value = 0;
  while (*text >= '0' && *text <= '9') value = value * 10 + (*text++ - '0');
  return value;
}

static void stage(const char* name) { write_file(STAGE_PATH, name); }

static int ends_with(const char* text, const char* suffix) {
  const int n = str_len(text);
  const int m = str_len(suffix);
  if (m > n) return 0;
  return str_cmp(text + n - m, suffix) == 0;
}

static void numbered_path(char* out, const char* dir, int number, const char* ext) {
  out[0] = 0;
  char* end = str_cat(out, dir);
  end = uint_to_str(end, (unsigned)number);
  str_cat(end, ext);
}

static int heartbeat_age_seconds(void) {
  struct stat st;
  if (stat(HEARTBEAT_PATH, &st) != 0) return -1;
  SceKernelTimeval now;
  sceKernelGettimeofday(&now);
  return (int)(now.tv_sec - st.st_mtim.tv_sec);
}

static void park_forever(void) {
  for (;;) sceKernelSleep(60);  // returning into the host process is not safe
}

static void write_result(int number, int ok, const char* detail) {
  char path[160];
  char text[512];
  text[0] = 0;
  numbered_path(path, RESULTS_DIR, number, ".txt");
  char* end = text;
  if (ok) end = str_cat(end, "ok "); else end = str_cat(end, "err ");
  str_cat(end, detail);
  write_file(path, text);
}

static void handle_command(int number, const char* path) {
  stage("cmd-read");
  if (read_file(path, g_line, sizeof(g_line)) < 0) return;

  if (str_cmp(g_line, "stop") == 0) {
    write_result(number, 1, "stopped");
    unlink(path);
    park_forever();
  }

  if (str_ncmp(g_line, "install ", 8) == 0) {
    char* pkg = g_line + 8;
    while (*pkg == ' ' || *pkg == '\r' || *pkg == '\n') ++pkg;
    for (int i = str_len(pkg) - 1; i >= 0; --i) {
      if (pkg[i] == '\r' || pkg[i] == '\n') pkg[i] = 0;
    }
    stage("install");
    g_detail[0] = 0;
    const int ok = install_package(pkg, g_detail, sizeof(g_detail));
    stage("install-done");
    write_result(number, ok, g_detail);
    stage("install-result");
  } else if (g_line[0]) {
    write_result(number, 0, "bad command");
  }
  unlink(path);
}

int _main(void) {
  initKernel();
  stage("kernel");

  mkdir("/data/pacman", 0777);
  mkdir(WORKER_DIR, 0777);
  mkdir(INBOX_DIR, 0777);
  mkdir(RESULTS_DIR, 0777);
  stage("dirs");

  const int age = heartbeat_age_seconds();
  stage("stat");
  if (age >= 0 && age <= 10) park_forever();  // another worker is alive

  unsigned counter = 0;
  for (;;) {
    char beat[32];
    beat[0] = 0;
    char* end = str_cat(beat, "w");
    uint_to_str(end, counter++);
    write_file(HEARTBEAT_PATH, beat);
    stage("beat");

    const int fd = open(INBOX_DIR, O_RDONLY, 0);
    if (fd >= 0) {
      char entries[2048];
      int n = 0;
      while ((n = getdents(fd, entries, sizeof(entries))) > 0) {
        int pos = 0;
        while (pos < n) {
          struct dirent* entry = (struct dirent*)(entries + pos);
          if (entry->d_reclen == 0) break;
          if (entry->d_name[0] != '.' && ends_with(entry->d_name, ".cmd")) {
            stage("found");
            numbered_path(g_path, INBOX_DIR, str_to_int(entry->d_name), ".cmd");
            handle_command(str_to_int(entry->d_name), g_path);
          }
          pos += entry->d_reclen;
        }
      }
      close(fd);
    }
    stage("scan");
    sceKernelSleep(2);
  }
}
