#pragma once
#include <string>

#include "core/worker_ipc.hpp"

// Sends the worker ELF to GoldHEN's PayLoader (127.0.0.1:9090).
bool send_worker_payload(const std::string& elf_path, std::string& error);

// True when the worker's heartbeat is fresh.
bool worker_alive();

// Writes the command into the worker inbox. Returns its number, or -1.
int send_worker_command(const WorkerCommand& cmd);

// Reads and deletes the oldest result. False when there is none.
bool poll_worker_result(std::string& result);
