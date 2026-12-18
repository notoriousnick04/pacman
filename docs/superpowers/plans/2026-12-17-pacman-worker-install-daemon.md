# Pacman Worker (install daemon) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A privileged companion payload that installs PKGs from `/data/pkg/` on request, driven by the store app through file-based IPC.

**Architecture:** Two binaries from one repo: the store app (OpenOrbis + SDL2/ImGui) and a tiny `worker` ELF (OpenOrbis, no UI) that the app sends to GoldHEN's PayLoader (`127.0.0.1:9090`). The worker loops forever, writes a heartbeat, and processes text commands from `/data/pacman/worker/inbox`, driving the console's install service (AppInstUtil + BGFT, the DPI payload sequence). All protocol logic is platform-free and host-tested.

**Tech Stack:** C++17, OpenOrbis toolchain v0.5.4, musl sockets, cJSON, GoldHEN PayLoader (binloader 9090).

**Spec:** `docs/superpowers/specs/2026-12-17-worker-daemon-design.md`

## Global Constraints

- IPC lives only under `/data/pacman/worker/`: `heartbeat`, `inbox/<n>.cmd`, `results/<n>.txt`.
- Commands are one line: `install <path>` or `stop`. Only `.pkg` files under `/data/pkg/` may be installed.
- Results are one line: `ok <detail>` or `err <message>`.
- Command numbers are `max(existing in inbox + results) + 1`.
- The worker refuses to start when the heartbeat is fresh (< 10 s) - single instance.
- The worker never touches the network or the download queue.
- BGFT sees the global VFS: `/data/...` is passed to it as `/user/data/...`.
- The app never blocks on the worker; a fresh heartbeat is the only liveness signal.
- The store never deletes anything under `/data/pkg/`.

## Review Focus

- **Binloader off / unreachable:** START WORKER says so clearly; the app keeps running.
- **Second worker sent while one runs:** the new worker exits immediately; no double installs.
- **Stale inbox/results after reboot:** a stale result can never answer a new command (sequence continues past every existing number).
- **Install command for a missing or non-PKG file:** the worker answers `err ...`, installs nothing.
- **Two INSTALL presses:** the app disables INSTALL while a command is unanswered; the worker handles commands in order.

---

### Task 1: Worker IPC protocol

**Files:**
- Create: `src/core/worker_ipc.hpp`, `src/core/worker_ipc.cpp`, `tests/test_worker_ipc.cpp`

**Interfaces:**
- Produces:
```cpp
struct WorkerCommand {
  enum class Kind { Install, Stop };
  Kind kind = Kind::Stop;
  std::string path;
};
bool parse_worker_command(const std::string& line, WorkerCommand& out);  // trailing \r\n ok
std::string worker_command_line(const WorkerCommand& cmd);               // "install <path>" / "stop"
bool is_installable_path(const std::string& path);  // "/data/pkg/" prefix, ".pkg" suffix
std::string worker_result_line(bool ok, const std::string& detail);      // "ok ..." / "err ..."
int next_command_number(const std::vector<std::string>& file_names);     // max numeric prefix + 1
bool heartbeat_fresh(unsigned long age_ms);                             // age_ms <= 10000
```

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_worker_ipc.cpp
#include "harness.hpp"
#include "core/worker_ipc.hpp"

TEST(parses_install_and_stop) {
  WorkerCommand cmd;
  CHECK(parse_worker_command("install /data/pkg/a.pkg\r\n", cmd));
  CHECK(cmd.kind == WorkerCommand::Kind::Install);
  CHECK_EQ(cmd.path, std::string("/data/pkg/a.pkg"));
  CHECK(parse_worker_command("stop", cmd));
  CHECK(cmd.kind == WorkerCommand::Kind::Stop);
  CHECK(!parse_worker_command("", cmd));
  CHECK(!parse_worker_command("frobnicate", cmd));
}

TEST(round_trips_command_lines) {
  WorkerCommand cmd;
  CHECK(parse_worker_command(worker_command_line({WorkerCommand::Kind::Install, "/data/pkg/x.pkg"}), cmd));
  CHECK_EQ(cmd.path, std::string("/data/pkg/x.pkg"));
  CHECK_EQ(worker_command_line({WorkerCommand::Kind::Stop, ""}), std::string("stop"));
}

TEST(installable_paths_only) {
  CHECK(is_installable_path("/data/pkg/game.pkg"));
  CHECK(!is_installable_path("/data/pkg/game.zip"));
  CHECK(!is_installable_path("/data/pacman/config.json"));
  CHECK(!is_installable_path("/data/pkg/../pacman/config.json"));
  CHECK(!is_installable_path("relative.pkg"));
}

TEST(result_lines) {
  CHECK_EQ(worker_result_line(true, "task 12 started"), std::string("ok task 12 started"));
  CHECK_EQ(worker_result_line(false, "0x80990039"), std::string("err 0x80990039"));
}

TEST(next_command_number_scans_all_names) {
  CHECK_EQ(next_command_number({"1.cmd", "3.cmd", "2.txt", "junk"}), 4);
  CHECK_EQ(next_command_number({}), 1);
}

TEST(heartbeat_freshness) {
  CHECK(heartbeat_fresh(0));
  CHECK(heartbeat_fresh(10000));
  CHECK(!heartbeat_fresh(10001));
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/worker_ipc.hpp: No such file`.

- [ ] **Step 3: Implement `worker_ipc.hpp` / `worker_ipc.cpp`**

`is_installable_path`: must start with `/data/pkg/`, must not contain `..`, must end with `.pkg` (case-insensitive). `next_command_number`: for each name, take the leading digits (`strtol` style) and keep the maximum; return max + 1.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/worker_ipc.hpp src/core/worker_ipc.cpp tests/test_worker_ipc.cpp
git commit -m "feat: worker IPC protocol"
```

---

### Task 2: Worker program skeleton (heartbeat, single instance, stop)

**Files:**
- Create: `worker/Makefile`, `worker/main.cpp`

**Interfaces:**
- Consumes: `worker_ipc.hpp` (Task 1).
- Produces: `worker/pacman-worker.elf` (`make -C worker`), whose `main` never returns while running.

- [ ] **Step 1: Write `worker/Makefile`**

Like the app's `ps4` target but with no SDL/ImGui: sources `worker/*.cpp` plus `src/core/worker_ipc.cpp`, `-lc -lkernel -lc++`, output `pacman-worker.elf`. Include paths `-I ../src`.

- [ ] **Step 2: Write `worker/main.cpp`**

```cpp
// Runs as a payload thread inside GoldHEN's process: loop forever, write a
// heartbeat, and process inbox commands in numeric order.
constexpr const char* kDir = "/data/pacman/worker";
```

Behaviour:
- `mkdir` kDir, `inbox`, `results` (0777, ignore errors).
- Read `heartbeat` (contains `<pid> <counter>`): if the mtime is fresh (`time(nullptr) - st_mtime <= 10`), exit `return 0;` (single instance).
- Loop: rewrite `heartbeat` with `getpid()` and an increasing counter; then list `inbox`, sort numerically, for each `*.cmd`: read `parse_worker_command`; `stop` → write result, remove cmd, return 0; `install` → (Task 3) install, write result; remove cmd. `sleep(2)`.
- File helpers use plain `FILE*`.

- [ ] **Step 3: Build**

Run: `make -C worker`
Expected: `worker/pacman-worker.elf` produced (`file` says ELF 64-bit x86-64).

- [ ] **Step 4: Commit**

```bash
git add worker/
git commit -m "feat: worker payload skeleton with heartbeat and inbox"
```

---

### Task 3: Worker install command

**Files:**
- Create: `worker/install.cpp`, `worker/install.hpp`

**Interfaces:**
- Produces: `std::string install_package(const std::string& path);` returning a result detail (`"task N started"` or an error code text).

- [ ] **Step 1: Implement the install sequence** (DPI payload reference: `Payload/main.c` of DirectPackageInstaller)

- `dlopen`/`dlsym`: `libSceUserService.sprx` (`sceUserServiceInitialize`, `sceUserServiceGetForegroundUser`, `sceUserServiceTerminate`), `libSceAppInstUtil.sprx` (`sceAppInstUtilInitialize`, `sceAppInstUtilGetTitleIdFromPkg`), `libSceBgft.sprx` (`sceBgftServiceIntInit`, `sceBgftServiceIntDownloadRegisterTaskByStorageEx`, `sceBgftServiceDownloadStartTask`).
- Init user service, get uid, terminate; `sceAppInstUtilInitialize()` (0 or already-init ok).
- `sceAppInstUtilGetTitleIdFromPkg(path, title_id, &is_app)` - fail on error.
- BGFT init with a 1 MiB heap (static buffer via `mmap`).
- `OrbisBgftDownloadParamEx params{}`: `userId = uid`, `entitlementType = 5`, `id = ""`, `contentUrl = "/user" + path` when path starts with `/data/`, `contentName = title_id`, `iconPath = ""`, `playgoScenarioId = "0"`, `option = ORBIS_BGFT_TASK_OPT_DISABLE_CDN_QUERY_PARAM`, `slot = 0`.
- `sceBgftServiceIntDownloadRegisterTaskByStorageEx(&params, &task_id)`; on error return the hex code; then `sceBgftServiceDownloadStartTask(task_id)`; return `"task <id> started"` on success.
- Init once (static), reuse across commands.

- [ ] **Step 2: Wire into `main.cpp`** for `install` commands; log and write the result line.

- [ ] **Step 3: Build**

Run: `make -C worker`
Expected: links.

- [ ] **Step 4: Commit**

```bash
git add worker/
git commit -m "feat: worker installs PKGs through AppInstUtil and BGFT"
```

---

### Task 4: App-side worker control

**Files:**
- Create: `src/platform/ps4/ps4_worker_ctl.hpp`, `src/platform/ps4/ps4_worker_ctl.cpp`

**Interfaces:**
- Produces:
```cpp
bool send_worker_payload(const std::string& elf_path, std::string& error);  // binloader 9090
bool worker_alive();                                                       // heartbeat fresh
bool send_worker_command(const WorkerCommand& cmd);
bool poll_worker_result(std::string& result);                               // oldest result, then deletes it
```

- [ ] **Step 1: Implement**

- `send_worker_payload`: read the ELF into memory (cap 8 MiB), `socket(AF_INET, SOCK_STREAM)`, connect `127.0.0.1:9090`, send all bytes, close. On any failure fill `error` with the code.
- `worker_alive`: `stat("/data/pacman/worker/heartbeat")`, `time(nullptr) - st_mtime <= 10`.
- `send_worker_command`: ensure dirs; list `inbox` + `results`; `next_command_number`; write `inbox/<n>.cmd` with `worker_command_line(cmd)`.
- `poll_worker_result`: find the lowest numeric `results/<n>.txt`, read, delete, return the line.

- [ ] **Step 2: Build**

Run: `make ps4`
Expected: links.

- [ ] **Step 3: Commit**

```bash
git add src/platform/ps4/ps4_worker_ctl.hpp src/platform/ps4/ps4_worker_ctl.cpp
git commit -m "feat: app-side worker control (binloader, heartbeat, commands)"
```

---

### Task 5: UI - worker menu, install action, selection

**Files:**
- Modify: `src/ui/app.hpp`, `src/ui/app.cpp`, `src/ui/flow.hpp`, `src/ui/flow.cpp`, `tests/test_flow.cpp`
- Modify: `Makefile` (stage `worker/pacman-worker.elf` into the PKG as `assets/worker/pacman-worker.elf`)

**Interfaces:**
- Consumes: Task 4.
- Produces: `AppState` gains `int download_index = 0;` and `bool worker_running = false;`. `kOptionsCount` becomes 2: `{"START WORKER", "ABOUT"}`; `FlowAction` gains `StartWorker`.

- [ ] **Step 1: Flow tests**

```cpp
TEST(options_activate_start_worker) {
  AppState s; s.optionsIndex = 0;
  CHECK(options_activate(s) == FlowAction::StartWorker);
}
```
(`options_activate_about` moves to index 1.)

- [ ] **Step 2: Run to see it fail** (`make test`) - then implement flow changes.

- [ ] **Step 3: App wiring**

- At startup: `state.worker_running = worker_alive();` refreshed every 2 s in the loop.
- `START WORKER`: `send_worker_payload(find_asset("assets/worker/pacman-worker.elf"), error)`; toast ok/error; warn clearly if binloader is unreachable.
- Downloads list: DPAD moves `download_index` (clamped); for the selected DONE job whose `save_path` is a `.pkg` and `worker_running` and no unanswered command: show `X INSTALL`; pressing Cross sends `install <save_path>` and sets `job.note = "install requested"`.
- Footer hint reflects the selected row's action.
- Draw `WORKER: RUNNING/STOPPED` small in the downloads panel.
- Poll results each loop: `poll_worker_result` → toast the line.

- [ ] **Step 4: Makefile**

`pkg` depends on `worker/pacman-worker.elf`; stage it as `$(PKGDIR)/assets/worker/pacman-worker.elf`.

- [ ] **Step 5: Run tests and build**

Run: `make test && make ps4 && make pkg`
Expected: all succeed.

- [ ] **Step 6: Commit**

```bash
git add Makefile src/ui tests/test_flow.cpp
git commit -m "feat: worker controls and PKG install action in the UI"
```

---

### Task 6: Console verification + README

- [ ] **Step 1: Console check (human partner)**

Enable GoldHEN → Debug Settings → Server Settings → PayLoader Server (9090). Install the PKG, download a small PKG, press X INSTALL, confirm the system notification installs it. Close the app and confirm the worker keeps the heartbeat fresh. Press INSTALL twice quickly and confirm only one command is sent.

- [ ] **Step 2: README** - document the worker, the PayLoader requirement and the IPC folder.

- [ ] **Step 3: Commit**

```bash
git add README.md
git commit -m "docs: worker companion"
```
