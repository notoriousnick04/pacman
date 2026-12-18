#include "platform/ps4/ps4_worker_ctl.hpp"

#include <dirent.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static uint32_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(ts.tv_sec) * 1000u + static_cast<uint32_t>(ts.tv_nsec / 1000000);
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.hpp"

namespace {

constexpr const char* kDir = "/data/pacman/worker";
constexpr const char* kInbox = "/data/pacman/worker/inbox";
constexpr const char* kResults = "/data/pacman/worker/results";
constexpr const char* kHeartbeat = "/data/pacman/worker/heartbeat";
constexpr int kBinloaderPort = 9090;
constexpr size_t kMaxPayload = 8 * 1024 * 1024;

void ensure_dirs() {
  mkdir("/data/pacman", 0777);
  mkdir(kDir, 0777);
  mkdir(kInbox, 0777);
  mkdir(kResults, 0777);
}

std::vector<std::string> list_names(const char* path) {
  std::vector<std::string> names;
  DIR* dir = opendir(path);
  if (!dir) return names;
  while (dirent* entry = readdir(dir)) {
    const std::string name = entry->d_name;
    if (name != "." && name != "..") names.push_back(name);
  }
  closedir(dir);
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

bool write_file(const std::string& path, const std::string& text) {
  FILE* f = std::fopen(path.c_str(), "w");
  if (!f) return false;
  const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
  std::fclose(f);
  return ok;
}

}  // namespace

bool send_worker_payload(const std::string& elf_path, std::string& error) {
  std::string payload = read_file(elf_path);
  if (payload.empty()) {
    error = "worker payload not found: " + elf_path;
    return false;
  }
  if (payload.size() > kMaxPayload) {
    error = "worker payload too large";
    return false;
  }

  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    error = "socket failed";
    return false;
  }

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kBinloaderPort);
  addr.sin_addr.s_addr = htonl(0x7F000001);  // 127.0.0.1
  if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    error = "GoldHEN PayLoader is not reachable on port 9090";
    close(fd);
    return false;
  }

  size_t sent = 0;
  while (sent < payload.size()) {
    const ssize_t n = send(fd, payload.data() + sent, payload.size() - sent, 0);
    if (n <= 0) {
      error = "sending the payload failed";
      close(fd);
      return false;
    }
    sent += static_cast<size_t>(n);
  }
  close(fd);
  return true;
}

bool worker_alive() {
  // The SDK's struct stat does not match the console's kernel layout (mtime
  // reads as garbage), so liveness is judged by the heartbeat text changing.
  static std::string last_content;
  static uint32_t last_change = 0;
  static bool seen_change = false;

  const std::string content = read_file(kHeartbeat);
  const uint32_t now = monotonic_ms();
  if (content != last_content) {
    // A leftover file from a previous boot is not a change.
    if (!last_content.empty()) seen_change = true;
    last_content = content;
    last_change = now;
  }
  const bool alive = seen_change && !content.empty() && now - last_change < 10000;

  static int last = -1;
  if (static_cast<int>(alive) != last) {
    last = static_cast<int>(alive);
    app_log("worker: alive=%d (heartbeat '%s')", alive ? 1 : 0, content.c_str());
  }
  return alive;
}

int send_worker_command(const WorkerCommand& cmd) {
  ensure_dirs();
  std::vector<std::string> names = list_names(kInbox);
  for (const std::string& name : list_names(kResults)) names.push_back(name);
  const int number = next_command_number(names);
  if (!write_file(std::string(kInbox) + "/" + std::to_string(number) + ".cmd",
                  worker_command_line(cmd))) {
    return -1;
  }
  return number;
}

bool poll_worker_result(std::string& result) {
  std::vector<std::string> names = list_names(kResults);
  if (names.empty()) return false;
  std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
    return std::atoi(a.c_str()) < std::atoi(b.c_str());
  });
  const std::string path = std::string(kResults) + "/" + names.front();
  result = read_file(path);
  while (!result.empty() && (result.back() == '\n' || result.back() == '\r')) result.pop_back();
  remove(path.c_str());
  return true;
}
