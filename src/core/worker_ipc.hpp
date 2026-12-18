#pragma once
#include <string>
#include <vector>

struct WorkerCommand {
  enum class Kind { Install, Stop };
  Kind kind = Kind::Stop;
  std::string path;
};

// One line, trailing \r\n tolerated: "install <path>" or "stop".
bool parse_worker_command(const std::string& line, WorkerCommand& out);
std::string worker_command_line(const WorkerCommand& cmd);

// Only ".pkg" files directly under /data/pkg/ (no "..").
bool is_installable_path(const std::string& path);

std::string worker_result_line(bool ok, const std::string& detail);

// Highest leading number among the names, plus one (1 when none).
int next_command_number(const std::vector<std::string>& file_names);

bool heartbeat_fresh(unsigned long age_ms);  // <= 10 s
