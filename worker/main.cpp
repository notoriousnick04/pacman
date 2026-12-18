// Pacman worker: a payload that runs as a thread inside GoldHEN's process.
// It loops forever, keeps a heartbeat fresh, and processes the app's inbox
// commands in numeric order (install PKGs, stop).
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/worker_ipc.hpp"
#include "install.hpp"

namespace {

constexpr const char* kDir = "/data/pacman/worker";
constexpr const char* kInbox = "/data/pacman/worker/inbox";
constexpr const char* kResults = "/data/pacman/worker/results";
constexpr const char* kHeartbeat = "/data/pacman/worker/heartbeat";

void ensure_dirs() {
  mkdir("/data/pacman", 0777);
  mkdir(kDir, 0777);
  mkdir(kInbox, 0777);
  mkdir(kResults, 0777);
}

bool heartbeat_age_ms(unsigned long& age_ms) {
  struct stat st;
  if (stat(kHeartbeat, &st) != 0) return false;
  const long age = static_cast<long>(time(nullptr)) - static_cast<long>(st.st_mtime);
  age_ms = age <= 0 ? 0 : static_cast<unsigned long>(age) * 1000;
  return true;
}

void write_heartbeat(unsigned counter) {
  FILE* f = std::fopen(kHeartbeat, "w");
  if (!f) return;
  std::fprintf(f, "%d %u\n", static_cast<int>(getpid()), counter);
  std::fclose(f);
}

std::vector<std::string> list_with_suffix(const char* path, const char* suffix) {
  std::vector<std::string> names;
  DIR* dir = opendir(path);
  if (!dir) return names;
  const size_t suffix_len = std::strlen(suffix);
  while (dirent* entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name.size() > suffix_len &&
        name.compare(name.size() - suffix_len, suffix_len, suffix) == 0) {
      names.push_back(name);
    }
  }
  closedir(dir);
  std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
    return std::atoi(a.c_str()) < std::atoi(b.c_str());
  });
  return names;
}

std::string read_file(const std::string& path) {
  std::string text;
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return text;
  char buf[512];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
  std::fclose(f);
  return text;
}

void write_file(const std::string& path, const std::string& text) {
  FILE* f = std::fopen(path.c_str(), "w");
  if (!f) return;
  std::fwrite(text.data(), 1, text.size(), f);
  std::fputc('\n', f);
  std::fclose(f);
}

}  // namespace

namespace {

void park_forever() {
  for (;;) sleep(60);  // returning into the host process is not safe
}

}  // namespace

extern "C" int worker_main() {
  ensure_dirs();

  unsigned long age = 0;
  if (heartbeat_age_ms(age) && heartbeat_fresh(age)) {
    park_forever();  // another worker is alive
  }

  unsigned counter = 0;
  for (;;) {
    write_heartbeat(counter++);
    for (const std::string& name : list_with_suffix(kInbox, ".cmd")) {
      const std::string path = std::string(kInbox) + "/" + name;
      const std::string number = name.substr(0, name.size() - 4);
      const std::string text = read_file(path);

      WorkerCommand cmd;
      std::string result;
      if (!parse_worker_command(text, cmd)) {
        result = worker_result_line(false, "bad command");
      } else if (cmd.kind == WorkerCommand::Kind::Stop) {
        write_file(std::string(kResults) + "/" + number + ".txt",
                   worker_result_line(true, "stopped"));
        remove(path.c_str());
        park_forever();
      } else if (!is_installable_path(cmd.path)) {
        result = worker_result_line(false, "not an installable path");
      } else {
        std::string detail;
        const bool ok = install_package(cmd.path, detail);
        result = worker_result_line(ok, detail);
      }

      write_file(std::string(kResults) + "/" + number + ".txt", result);
      remove(path.c_str());
    }
    sleep(2);
  }
}
