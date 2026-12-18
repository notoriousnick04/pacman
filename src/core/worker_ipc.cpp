#include "core/worker_ipc.hpp"

#include <cctype>
#include <cstdlib>

namespace {

std::string trimmed(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos) return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

}  // namespace

bool parse_worker_command(const std::string& line, WorkerCommand& out) {
  const std::string text = trimmed(line);
  if (text == "stop") {
    out = {WorkerCommand::Kind::Stop, ""};
    return true;
  }
  const std::string prefix = "install ";
  if (text.rfind(prefix, 0) == 0) {
    const std::string path = trimmed(text.substr(prefix.size()));
    if (path.empty()) return false;
    out = {WorkerCommand::Kind::Install, path};
    return true;
  }
  return false;
}

std::string worker_command_line(const WorkerCommand& cmd) {
  if (cmd.kind == WorkerCommand::Kind::Install) return "install " + cmd.path;
  return "stop";
}

bool is_installable_path(const std::string& path) {
  const std::string prefix = "/data/pkg/";
  if (path.rfind(prefix, 0) != 0) return false;
  if (path.find("..") != std::string::npos) return false;
  const std::string l = lower(path);
  return l.size() > prefix.size() + 4 && l.compare(l.size() - 4, 4, ".pkg") == 0;
}

std::string worker_result_line(bool ok, const std::string& detail) {
  return (ok ? "ok " : "err ") + detail;
}

int next_command_number(const std::vector<std::string>& file_names) {
  int max_number = 0;
  for (const std::string& name : file_names) {
    char* end = nullptr;
    const long value = std::strtol(name.c_str(), &end, 10);
    if (end != name.c_str() && value > max_number) {
      max_number = static_cast<int>(value);
    }
  }
  return max_number + 1;
}

bool heartbeat_fresh(unsigned long age_ms) { return age_ms <= 10000; }
