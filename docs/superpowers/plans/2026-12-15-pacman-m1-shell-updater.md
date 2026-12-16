# Pacman M1 (Shell + Updater) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Ship `Pacman` v0.1.0 - a PS4 homebrew PKG with a downloads screen, an options menu, and a self-updater that checks GitHub Releases and installs the new PKG through the console's BGFT service.

**Architecture:** C++17 app for PS4 using the OpenOrbis toolchain, SDL2 and ImGui (SDL_Renderer2 backend). Core logic (semver, config, release parsing, update orchestration, UI flow) is platform-free and unit-tested on the host; PS4-specific pieces (HTTP over libSceHttp/Ssl, BGFT install) sit behind small injectable interfaces. Packaging uses a `.gp4` project and LibOrbisPkg; CI builds the PKG and attaches it plus `update.json` to GitHub releases.

**Tech Stack:** C++17, OpenOrbis PS4 Toolchain v0.5.4, SDL2 (OpenOrbis port), ImGui (SDL2 + SDL_Renderer2 backends), cJSON, .NET SDK + LibOrbisPkg (PKG packaging), GitHub Actions.

**Spec:** `docs/superpowers/specs/2026-12-15-ps4-pkg-store-design.md`

## Global Constraints

- App name `Pacman`; `TITLE_ID = "PKGM00001"`; `CONTENT_ID = "IV0000-PKGM00001_00-PACMAN0000000001"` - both fixed forever so updates install over the app.
- `APP_VERSION = "0.1.0"` in `src/app_info.h`; releases are tagged `vX.Y.Z`.
- Writable data lives in `/data/pacman/`; app files are read-only.
- Config file `/data/pacman/config.json` keys: `skipUpdateCheck` (bool), `updateRepo` (string, default `notoriousnick04/pacman`), `torboxApiKey` (string), `insecureTls` (bool).
- Update repo is public; all update requests are unauthenticated.
- BGFT call sequence and structs are ported from DPI's payload (`/tmp/opencode/DPI/Payload/main.c`, `struct.h`, `info.c`): init AppInstUtil + BGFT, register URL task, start task.
- Release assets are exactly `pacman-vX.Y.Z.pkg` and `update.json`; `update.json` = `{"version":"X.Y.Z","pkg":{"url":"<pkg asset url>","size":<bytes>}}`.
- HTTP responses must be bounded (< 1 MiB) and time out (10 s connect/read) so the UI never hangs forever.
- Host build (`make test`) compiles only `src/core`, `src/ui/flow.*` and `tests/` - no SDL2/ImGui/PS4 code.
- No piracy: the app only fetches URLs the user provides.

## Review Focus

- **No internet / GitHub unreachable at startup:** app still opens, shows the downloads screen and an error toast; never blocks or crashes.
- **Release missing `.pkg` or `update.json`:** clear "no installable package" message; BGFT is never called.
- **Corrupt or unwritable config:** defaults are used, the corrupt file is preserved as `config.json.bak`, the app starts.
- **`min-updater` guard:** an old app must refuse to install and tell the user to update manually.
- **BGFT error codes** (already installed, insufficient space, stale notification task): mapped to a human message; the UI never claims "installing" unless the task actually started.
- **Malformed/pre-release tags** (`v0.3.0-beta`, `banana`): parsed to major.minor.patch when possible, rejected cleanly otherwise.

---

### Task 1: Toolchain + project skeleton that builds a PS4 ELF

**Files:**
- Create: `.gitignore`, `Makefile`, `src/main.cpp`, `src/app_info.h`

**Interfaces:**
- Produces: `make ps4` -> `build/pacman.elf`; `src/app_info.h` constants (see Global Constraints) used by every later task.

- [ ] **Step 1: Init repo**

```bash
cd /home/anatolio/pacman
git init -b main
printf 'build/\n*.pkg\ntoolchain/\n.dotnet/\n' > .gitignore
```

- [ ] **Step 2: Install the OpenOrbis toolchain**

```bash
mkdir -p ~/opt/orbis
curl -L -o /tmp/toolchain-llvm-18.tar.gz \
  https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
tar -xzf /tmp/toolchain-llvm-18.tar.gz -C ~/opt/orbis
tar -tf /tmp/toolchain-llvm-18.tar.gz | head -20   # inspect layout, find bin/ and target/
```

- [ ] **Step 3: Verify the toolchain runs**

Run: `~/opt/orbis/bin/clang --version` (adjust path to the actual `bin/` found in Step 2)
Expected: clang 18.x.

- [ ] **Step 4: Get the reference flags**

```bash
git clone --depth 1 https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain /tmp/orbis-src
sed -n '1,80p' /tmp/orbis-src/samples/hello_world/Makefile
```

- [ ] **Step 5: Write `Makefile` (ps4 target only for now)**

Adapt `CFLAGS`/`LDFLAGS`/`LIBS` verbatim from the sample Makefile, with `ORBIS_SDK_DIR ?= $(HOME)/opt/orbis`, sources `src/**/*.cpp`, output `build/pacman.elf`, `-std=c++17`. Use the toolchain's `clang++` for C++.

- [ ] **Step 6: Write minimal `src/main.cpp` and `src/app_info.h`**

```cpp
// src/app_info.h
#pragma once
namespace app {
constexpr const char* kName = "Pacman";
constexpr const char* kVersion = "0.1.0";
constexpr const char* kTitleId = "PKGM00001";
constexpr const char* kContentId = "IV0000-PKGM00001_00-PACMAN0000000001";
constexpr const char* kUpdateRepo = "notoriousnick04/pacman";
constexpr const char* kDataDir = "/data/pacman";
}  // namespace app
```

```cpp
// src/main.cpp
int main() { return 0; }
```

- [ ] **Step 7: Build and verify**

Run: `make ps4 && file build/pacman.elf`
Expected: `ELF 64-bit LSB ... x86-64` and exit 0.

- [ ] **Step 8: Commit**

```bash
git add .gitignore Makefile src/
git commit -m "build: OpenOrbis skeleton building a PS4 ELF"
```

---

### Task 2: PKG packaging pipeline (first installable PKG)

**Files:**
- Create: `pkg/pacman.gp4`, `assets/icon0.png` (generated), `tools/gen_icon.py`, `tools/make_pkg.sh`
- Modify: `Makefile` (add `pkg` target)

**Interfaces:**
- Produces: `make pkg` -> `build/pacman.pkg`, installable on the console.

- [ ] **Step 1: Install .NET SDK**

Try the system package manager first (`pacman -S --needed dotnet-sdk` if permitted); otherwise, no-root install:

```bash
curl -sSL https://dot.net/v1/dotnet-install.sh -o /tmp/dotnet-install.sh
bash /tmp/dotnet-install.sh --channel 8.0 --install-dir ~/.dotnet
export PATH="$HOME/.dotnet:$PATH"
dotnet --version   # 8.x
```

- [ ] **Step 2: Build LibOrbisPkg**

```bash
git clone --depth 1 https://github.com/OpenOrbis/LibOrbisPkg /tmp/LibOrbisPkg
cd /tmp/LibOrbisPkg && dotnet build -c Release
dotnet run --project PkgEditor -- --help 2>&1 | head -30
```

Record the exact CLI (e.g. `PkgEditor <project.gp4> --make-pkg out.pkg`) in `tools/make_pkg.sh`.

- [ ] **Step 3: Generate a placeholder icon**

Write `tools/gen_icon.py` (pure Python, no deps) that draws a 512x512 pacman (yellow circle, mouth wedge) into a PNG using `zlib` + `struct`, and run it: `python3 tools/gen_icon.py assets/icon0.png`.

- [ ] **Step 4: Create `pkg/pacman.gp4`**

Follow LibOrbisPkg's GP4 schema (`/tmp/LibOrbisPkg/README.md`): volume/package settings, `TITLE_ID` and `CONTENT_ID` from Global Constraints, category `gd`, app files `pacman.elf` -> `eboot.bin`, `assets/icon0.png` -> `sce_sys/icon0.png`, version `01.00`.

- [ ] **Step 5: Write `tools/make_pkg.sh` and wire `make pkg`**

`make pkg` = `make ps4` then `tools/make_pkg.sh` (calls PkgEditor with the gp4 and output path).

- [ ] **Step 6: Verify the PKG is well-formed**

Run: `make pkg && ls -l build/pacman.pkg`
Expected: file exists, non-trivial size. Optionally re-open it with PkgEditor if it supports inspection.

- [ ] **Step 7: Console checkpoint (human partner)**

Install `build/pacman.pkg` via GoldHEN's package installer on the PS4. Expected: Pacman appears in the home menu and launches (black screen, then exits).
Note: if the console is not reachable at the time, record it as pending and move on - later tasks still build.

- [ ] **Step 8: Commit**

```bash
git add pkg/ assets/ tools/ Makefile
git commit -m "build: PKG packaging via LibOrbisPkg"
```

---

### Task 3: Host build + test harness + semver

**Files:**
- Create: `tests/harness.hpp`, `tests/main.cpp`, `tests/test_version.cpp`, `src/core/version.hpp`, `src/core/version.cpp`
- Modify: `Makefile` (add `test` target)

**Interfaces:**
- Produces: `struct Version { int major, minor, patch; }`; `bool parse_version(const std::string& text, Version& out)`; `int compare_version(const Version& a, const Version& b)` (-1/0/1); `std::string version_to_string(const Version& v)`.

- [ ] **Step 1: Write the harness**

```cpp
// tests/harness.hpp
#pragma once
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct TestCase { const char* name; std::function<void()> fn; };
std::vector<TestCase>& all_tests();
extern int g_failures;

struct TestRegistrar {
  TestRegistrar(const char* name, std::function<void()> fn) { all_tests().push_back({name, fn}); }
};

#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)
#define CHECK_EQ(a, b) do { auto va = (a); auto vb = (b); if (!(va == vb)) { std::printf("FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); ++g_failures; } } while (0)
#define TEST(name) \
  static void name(); \
  static TestRegistrar reg_##name(#name, name); \
  static void name()
```

```cpp
// tests/main.cpp
#include "harness.hpp"

std::vector<TestCase>& all_tests() { static std::vector<TestCase> t; return t; }
int g_failures = 0;

int main() {
  for (auto& t : all_tests()) {
    std::printf("[ RUN ] %s\n", t.name);
    t.fn();
  }
  std::printf(g_failures ? "[FAILED] %d\n" : "[ ALL PASSED ]\n", g_failures);
  return g_failures ? 1 : 0;
}
```

- [ ] **Step 2: Write the failing tests**

```cpp
// tests/test_version.cpp
#include "harness.hpp"
#include "core/version.hpp"

TEST(parses_v_prefixed_tag) {
  Version v;
  CHECK(parse_version("v0.2.0", v));
  CHECK_EQ(v.major, 0); CHECK_EQ(v.minor, 2); CHECK_EQ(v.patch, 0);
}

TEST(parses_two_components_as_zero_patch) {
  Version v;
  CHECK(parse_version("1.2", v));
  CHECK_EQ(v.patch, 0);
}

TEST(ignores_pre_release_suffix) {
  Version v;
  CHECK(parse_version("0.1.0-beta.2", v));
  CHECK_EQ(v.minor, 1);
}

TEST(rejects_garbage) {
  Version v;
  CHECK(!parse_version("banana", v));
  CHECK(!parse_version("", v));
  CHECK(!parse_version("1.2.3.4", v));
}

TEST(compares_versions) {
  CHECK_EQ(compare_version({0, 2, 0}, {0, 1, 9}), 1);
  CHECK_EQ(compare_version({0, 1, 0}, {0, 1, 0}), 0);
  CHECK_EQ(compare_version({1, 0, 0}, {1, 0, 1}), -1);
}
```

- [ ] **Step 3: Add the `test` target and run to see it fail**

`make test` compiles `tests/*.cpp` + `src/core/*.cpp` with the host compiler (`g++`/`clang++`, `-std=c++17 -I src -I tests`) into `build/run_tests`, then executes it.
Expected: compile error, `core/version.hpp: No such file`.

- [ ] **Step 4: Implement version.hpp/cpp**

Parse: optional leading `v`/`V`, 1-3 dot-separated non-empty digit groups, stop at `-`/`+` suffix; reject anything else.

- [ ] **Step 5: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`, exit 0.

- [ ] **Step 6: Commit**

```bash
git add Makefile tests/ src/core/version.hpp src/core/version.cpp
git commit -m "feat: semver parsing and host test harness"
```

---

### Task 4: Config load/save with cJSON

**Files:**
- Create: `third_party/cjson/cJSON.h`, `third_party/cjson/cJSON.c`, `src/core/config.hpp`, `src/core/config.cpp`, `tests/test_config.cpp`

**Interfaces:**
- Produces: `struct Config { bool skipUpdateCheck=false; std::string updateRepo=app::kUpdateRepo; std::string torboxApiKey; bool insecureTls=false; }`; `Config config_load(const std::string& path)`; `bool config_save(const Config& cfg, const std::string& path)`.

- [ ] **Step 1: Vendor cJSON**

```bash
mkdir -p third_party/cjson
curl -L -o third_party/cjson/cJSON.h https://raw.githubusercontent.com/DaveGamble/cJSON/master/cJSON.h
curl -L -o third_party/cjson/cJSON.c https://raw.githubusercontent.com/DaveGamble/cJSON/master/cJSON.c
```

- [ ] **Step 2: Write the failing tests**

```cpp
// tests/test_config.cpp
#include "harness.hpp"
#include "core/config.hpp"
#include <filesystem>
#include <fstream>

static std::string tmp(const char* name) {
  auto p = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(p);
  return p.string();
}

TEST(missing_file_gives_defaults) {
  Config c = config_load(tmp("pacman_cfg_missing") + "/config.json");
  CHECK_EQ(c.updateRepo, std::string("notoriousnick04/pacman"));
  CHECK(!c.skipUpdateCheck);
}

TEST(round_trips) {
  std::string p = tmp("pacman_cfg_rt") + "/config.json";
  Config c; c.skipUpdateCheck = true; c.torboxApiKey = "secret";
  CHECK(config_save(c, p));
  Config r = config_load(p);
  CHECK(r.skipUpdateCheck);
  CHECK_EQ(r.torboxApiKey, std::string("secret"));
}

TEST(corrupt_file_is_backed_up) {
  std::string dir = tmp("pacman_cfg_bad"); std::filesystem::create_directories(dir);
  std::string p = dir + "/config.json";
  std::ofstream(p) << "{ not json";
  Config c = config_load(p);
  CHECK_EQ(c.updateRepo, std::string("notoriousnick04/pacman"));
  CHECK(std::filesystem::exists(p + ".bak"));
}

TEST(unknown_keys_ignored) {
  std::string dir = tmp("pacman_cfg_unk"); std::filesystem::create_directories(dir);
  std::string p = dir + "/config.json";
  std::ofstream(p) << R"({"skipUpdateCheck": true, "futureKey": 42})";
  Config c = config_load(p);
  CHECK(c.skipUpdateCheck);
}
```

- [ ] **Step 3: Run to see it fail**

Run: `make test`
Expected: compile error, `core/config.hpp: No such file`.

- [ ] **Step 4: Implement config.hpp/cpp**

`config_load`: read whole file; on parse failure copy to `path + ".bak"` and return defaults; read known keys only. `config_save`: `std::filesystem::create_directories(parent)` then write pretty JSON.

- [ ] **Step 5: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 6: Commit**

```bash
git add third_party/cjson src/core/config.hpp src/core/config.cpp tests/test_config.cpp
git commit -m "feat: config load/save with corrupt-file backup"
```

---

### Task 5: GitHub release and update-manifest parsing

**Files:**
- Create: `src/core/release.hpp`, `src/core/release.cpp`, `tests/test_release.cpp`

**Interfaces:**
- Produces:
```cpp
struct ReleaseInfo {
  std::string tag;        // e.g. "v0.2.0"
  std::string pkgUrl;     // browser_download_url of the chosen .pkg asset ("" if none)
  std::string pkgName;    // asset name
  std::string manifestUrl;// update.json asset url ("" if none)
  std::string body;       // release body
  std::string minUpdater; // from a "min-updater: x.y.z" line in body ("" if none)
  bool hasPkg() const { return !pkgUrl.empty(); }
};
bool parse_latest_release(const std::string& json, ReleaseInfo& out);

struct UpdateManifest { std::string version; std::string pkgUrl; unsigned long pkgSize = 0; };
bool parse_update_manifest(const std::string& json, UpdateManifest& out);
```

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_release.cpp
#include "harness.hpp"
#include "core/release.hpp"

static const char* kRelease = R"({
  "tag_name": "v0.2.0",
  "body": "Notes\nmin-updater: 0.1.0\nmore",
  "assets": [
    {"name": "update.json", "browser_download_url": "https://x/update.json"},
    {"name": "pacman-v0.2.0.pkg", "browser_download_url": "https://x/pacman-v0.2.0.pkg"},
    {"name": "source.zip", "browser_download_url": "https://x/source.zip"}
  ]
})";

TEST(parses_release_assets_and_guard) {
  ReleaseInfo r;
  CHECK(parse_latest_release(kRelease, r));
  CHECK_EQ(r.tag, std::string("v0.2.0"));
  CHECK_EQ(r.pkgUrl, std::string("https://x/pacman-v0.2.0.pkg"));
  CHECK_EQ(r.manifestUrl, std::string("https://x/update.json"));
  CHECK_EQ(r.minUpdater, std::string("0.1.0"));
}

TEST(prefers_pacman_named_pkg) {
  ReleaseInfo r;
  CHECK(parse_latest_release(R"({"tag_name":"v1.0.0","assets":[
    {"name":"other.pkg","browser_download_url":"https://x/other.pkg"},
    {"name":"pacman-v1.0.0.pkg","browser_download_url":"https://x/pacman.pkg"}]})", r));
  CHECK_EQ(r.pkgUrl, std::string("https://x/pacman.pkg"));
}

TEST(no_pkg_asset_is_not_an_error_to_parse) {
  ReleaseInfo r;
  CHECK(parse_latest_release(R"({"tag_name":"v1.0.0","assets":[]})", r));
  CHECK(!r.hasPkg());
}

TEST(rejects_malformed_json) {
  ReleaseInfo r;
  CHECK(!parse_latest_release("not json", r));
}

TEST(parses_update_manifest) {
  UpdateManifest m;
  CHECK(parse_update_manifest(R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})", m));
  CHECK_EQ(m.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(m.pkgSize, 123ul);
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/release.hpp: No such file`.

- [ ] **Step 3: Implement release.hpp/cpp with cJSON**

Asset choice: among assets whose name ends in `.pkg` (case-insensitive), prefer names starting with `pacman` (case-insensitive), else the first. `manifestUrl`: first asset named exactly `update.json`. `minUpdater`: scan body lines for `min-updater:` and trim.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/release.hpp src/core/release.cpp tests/test_release.cpp
git commit -m "feat: parse GitHub release and update manifest"
```

---

### Task 6: HTTP abstraction (PS4 implementation + host stub)

**Files:**
- Create: `src/core/http.hpp`, `src/platform/host/host_http.cpp`, `src/platform/ps4/ps4_http.cpp`, `assets/cacert.pem`
- Modify: `Makefile` (include platform dirs in respective targets)

**Interfaces:**
- Produces:
```cpp
struct HttpResult { long status = 0; std::string body; std::string error; bool ok() const { return error.empty() && status >= 200 && status < 300; } };
using HttpGetFn = std::function<HttpResult(const std::string& url)>;
HttpGetFn make_platform_http(const std::string& caBundlePath, bool insecure);
```

- [ ] **Step 1: Vendor a CA bundle**

```bash
curl -L -o assets/cacert.pem https://curl.se/ca/cacert.pem
```

- [ ] **Step 2: Write `src/core/http.hpp`** (the interface above, includes `<functional>`, `<string>`).

- [ ] **Step 3: Host stub**

`host_http.cpp`: returns `{0, "", "network not available on host"}`; used only so the host build links.

- [ ] **Step 4: PS4 implementation**

`ps4_http.cpp` using libSceHttp/libSceSsl:
- Check whether the toolchain ships stubs: `ls $ORBIS_SDK_DIR/target/lib | grep -i http`; if present link them, otherwise `dlopen("/system/common/lib/libSceHttp.sprx")` + `dlsym` (same style as DPI's payload).
- Init: `sceSslInit` (pool), `sceHttpInit` (pool).
- Load the CA bundle from `caBundlePath` via `sceHttpsLoadCert`; when `insecure` skip cert verification via `sceHttpsDisableOption(SCE_HTTPS_FLAG_CN_CHECK | SCE_HTTPS_FLAG_VERIFY_ERROR)`.
- Request: `sceHttpCreateTemplate`, `sceHttpCreateConnectionWithURL`, `sceHttpCreateRequestWithURL(GET)`, `sceHttpSendRequest`, `sceHttpGetStatusCode`, then read the body loop with `sceHttpReadData` into a bounded `std::string` (cap 1 MiB), set timeouts (`sceHttpSetConnectTimeOut`/`sceHttpSetRecvTimeOut`, 10 s), and always delete handles.
- Any non-zero return code -> `HttpResult.error = "http error 0x...."` (hex).

- [ ] **Step 5: Build both targets and commit**

Run: `make test && make ps4`
Expected: both succeed.

```bash
git add src/core/http.hpp src/platform assets/cacert.pem Makefile
git commit -m "feat: HTTP abstraction with PS4 implementation"
```

---

### Task 7: Update check orchestration

**Files:**
- Create: `src/core/update.hpp`, `src/core/update.cpp`, `tests/test_update.cpp`

**Interfaces:**
- Consumes: `HttpGetFn` (Task 6), `parse_latest_release` / `parse_update_manifest` (Task 5), `Version` (Task 3).
- Produces:
```cpp
struct UpdateCheck {
  enum class Status { NotChecked, UpToDate, Available, ManualRequired, Error };
  Status status = Status::NotChecked;
  Version latest{};
  std::string pkgUrl;
  unsigned long pkgSize = 0;
  std::string error;
};
UpdateCheck check_for_update(const std::string& repo, const Version& current, const HttpGetFn& http);
```
- URLs: `https://api.github.com/repos/<repo>/releases/latest` then the `update.json` asset URL.

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_update.cpp
#include "harness.hpp"
#include "core/update.hpp"

static HttpGetFn fake_http(std::string latest, std::string manifest) {
  return [latest, manifest](const std::string& url) -> HttpResult {
    if (url.find("api.github.com") != std::string::npos) {
      if (latest.empty()) return {0, "", "connection refused"};
      return {200, latest, ""};
    }
    if (url.find("update.json") != std::string::npos) return {200, manifest, ""};
    return {404, "", "not found"};
  };
}

static const char* kRel = R"({"tag_name":"v0.2.0","body":"",
  "assets":[{"name":"pacman-v0.2.0.pkg","browser_download_url":"https://x/p.pkg"},
            {"name":"update.json","browser_download_url":"https://x/update.json"}]})";
static const char* kMan = R"({"version":"0.2.0","pkg":{"url":"https://x/p.pkg","size":123}})";

TEST(newer_release_is_available) {
  auto r = check_for_update("o/r", {0,1,0}, fake_http(kRel, kMan));
  CHECK(r.status == UpdateCheck::Status::Available);
  CHECK_EQ(r.pkgUrl, std::string("https://x/p.pkg"));
  CHECK_EQ(r.pkgSize, 123ul);
}

TEST(same_version_is_up_to_date) {
  auto r = check_for_update("o/r", {0,2,0}, fake_http(kRel, kMan));
  CHECK(r.status == UpdateCheck::Status::UpToDate);
}

TEST(network_error_is_reported) {
  auto r = check_for_update("o/r", {0,1,0}, fake_http("", ""));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(!r.error.empty());
}

TEST(min_updater_guard_requires_manual_update) {
  std::string rel = R"({"tag_name":"v9.0.0","body":"min-updater: 0.5.0","assets":[
    {"name":"pacman-v9.0.0.pkg","browser_download_url":"https://x/p.pkg"},
    {"name":"update.json","browser_download_url":"https://x/update.json"}]})";
  auto r = check_for_update("o/r", {0,1,0}, fake_http(rel, kMan));
  CHECK(r.status == UpdateCheck::Status::ManualRequired);
}

TEST(missing_pkg_asset_is_an_error) {
  std::string rel = R"({"tag_name":"v0.2.0","assets":[]})";
  auto r = check_for_update("o/r", {0,1,0}, fake_http(rel, kMan));
  CHECK(r.status == UpdateCheck::Status::Error);
  CHECK(r.error.find("package") != std::string::npos);
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/update.hpp: No such file`.

- [ ] **Step 3: Implement update.hpp/cpp**

Order of checks: HTTP error -> Error; release parse failure -> Error; no pkg -> Error; minUpdater > current -> ManualRequired; fetch manifest (its failure -> Error); tag version > current -> Available else UpToDate. Tag parse failure -> Error.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/update.hpp src/core/update.cpp tests/test_update.cpp
git commit -m "feat: GitHub update check with min-updater guard"
```

---

### Task 8: BGFT install wrapper

**Files:**
- Create: `src/core/bgft.hpp`, `src/platform/ps4/ps4_bgft.cpp`, `src/platform/host/host_bgft.cpp`, `tests/test_bgft.cpp`

**Interfaces:**
- Produces:
```cpp
struct BgftResult { bool ok = false; int code = 0; std::string message; };
using BgftInstallFn = std::function<BgftResult(const std::string& pkgUrl, unsigned long pkgSize)>;
std::string bgft_error_message(int code);
BgftInstallFn make_platform_bgft();
```

- [ ] **Step 1: Write the failing test**

```cpp
// tests/test_bgft.cpp
#include "harness.hpp"
#include "core/bgft.hpp"

TEST(maps_known_bgft_errors) {
  CHECK(bgft_error_message((int)0x80990088).find("already installed") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990086).find("notification") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990039).find("storage") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990085).find("storage") != std::string::npos);
  CHECK(bgft_error_message((int)0x80990001).find("0x80990001") != std::string::npos);
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/bgft.hpp: No such file`.

- [ ] **Step 3: Implement `bgft.hpp` + host stub**

`bgft.hpp`: interface above. `host_bgft.cpp`: returns `{false, 0, "BGFT not available on host"}`.

- [ ] **Step 4: Implement `ps4_bgft.cpp`**

Port from DPI's payload (`main.c` lines 53-133, `struct.h`):
- `dlopen`/`dlsym`: libSceUserService (`sceUserServiceInitialize`, `sceUserServiceGetForegroundUser`, `sceUserServiceTerminate`), libSceAppInstUtil (`sceAppInstUtilInitialize`), libSceBgft (`sceBgftServiceIntInit`, `sceBgftServiceDownloadRegisterTask`, `sceBgftServiceIntDebugDownloadRegisterPkg` (may be null), `sceBgftServiceIntDownloadStartTask`).
- Copy `bgft_download_param`, `bgft_init_params`, `bgft_task_option_t`, `BGFT_INVALID_TASK_ID`, `ORBIS_KERNEL_PRIO_FIFO_NORMAL` verbatim from DPI.
- Flow: init user service -> get user id -> terminate user service -> `sceAppInstUtilInitialize` -> `sceBgftServiceIntInit` (accept `0x80990001` as already-initialized) -> fill params (`user_id`, `entitlement_type = 5`, `id = app::kContentId`, `content_url = pkgUrl`, `content_name = app::kName`, `icon_path = ""`, `package_type = "PS4GD"`, `package_sub_type = ""`, `playgo_scenario_id = "0"`, `option = BGFT_TASK_OPTION_DISABLE_CDN_QUERY_PARAM`, `package_size = pkgSize`) -> `RegisterTask` -> on success `StartTask`.
- On success return `{true, 0, "install started"}`; on failure `{false, code, bgft_error_message(code)}`.
- Never call `sceBgftFinalize` before the task is running.

- [ ] **Step 5: Run tests + build**

Run: `make test && make ps4`
Expected: tests `[ ALL PASSED ]`; PS4 build links.

- [ ] **Step 6: Commit**

```bash
git add src/core/bgft.hpp src/platform/ps4/ps4_bgft.cpp src/platform/host/host_bgft.cpp tests/test_bgft.cpp
git commit -m "feat: BGFT install wrapper ported from DPI payload"
```

---

### Task 9: UI shell - SDL2 + ImGui, downloads screen, input

**Files:**
- Create: `third_party/imgui/` (vendored), `src/ui/input.hpp`, `src/ui/input.cpp`, `src/ui/app.hpp`, `src/ui/app.cpp`, `src/main.cpp` (rewrite)
- Modify: `Makefile` (link SDL2, imgui backends)

**Interfaces:**
- Produces: `struct InputState { bool up, down, left, right, confirm, back, menu; }`; `InputState poll_input()`; `int run_app();` (the SDL/ImGui main loop).

- [ ] **Step 1: Vendor ImGui**

Download a pinned ImGui release (record the version in `third_party/imgui/VERSION`), copy `imgui*.{h,cpp}`, `backends/imgui_impl_sdl2.{h,cpp}`, `backends/imgui_impl_sdlrenderer2.{h,cpp}`.

- [ ] **Step 2: Write input mapping**

`poll_input()`: pump the SDL event queue once per frame; set booleans for one frame on press. Keyboard fallback: arrows/Enter/Esc. Controller: DPAD and stick (up/down), Cross -> confirm, Circle -> back, Triangle or Options -> menu; button indices confirmed on console at Step 6 (SDL joystick button numbers differ between ports).

- [ ] **Step 3: Write the app UI**

`app.cpp`:
- `AppState` (Task 10 adds fields): `Config config; Screen screen = Screen::Downloads; int optionsIndex = 0; UpdateCheck update; std::string toast;`
- Downloads screen: top bar `"Pacman  v0.1.0"`, empty-state text `"No downloads yet."` / `"Pasting PKG links arrives in v0.2."`, footer `"Cross: select   Circle: back   Options: menu"`.
- Options overlay (ImGui modal window): items `Check for updates`, `Skip check on startup`, `About`, `Exit`, with a highlighted selection index; `back` closes it.
- Font: `ImGui::GetIO().Fonts->AddFontFromFileTTF("app0:/assets/fonts/ui.ttf", 28.0f)` if the asset exists, else default font. Add a font asset (`assets/fonts/ui.ttf`, an OFL font such as Inter) to the PKG.
- `main.cpp`: `SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK)`, 1920x1080 window, `SDL_CreateRenderer`, ImGui context + both backends, config load, loop until quit: poll_input -> draw -> render.

- [ ] **Step 4: Build**

Run: `make ps4`
Expected: links; `build/pacman.elf` produced.

- [ ] **Step 5: Package and verify on console (human partner)**

`make pkg`, install, launch. Expected: downloads screen renders, DPAD moves selection, Options opens the menu, Circle closes it, Exit quits.

- [ ] **Step 6: Commit**

```bash
git add third_party/imgui src/ui src/main.cpp Makefile assets/fonts
git commit -m "feat: SDL2+ImGui shell with downloads screen and options menu"
```

---

### Task 10: Update flow wiring (pure transitions + UI)

**Files:**
- Create: `src/ui/flow.hpp`, `src/ui/flow.cpp`, `tests/test_flow.cpp`
- Modify: `src/ui/app.hpp`, `src/ui/app.cpp`, `src/main.cpp`

**Interfaces:**
- Consumes: `Config`, `UpdateCheck`, `BgftResult`, `AppState` from `ui/app.hpp`.
- Produces (in `ui/flow.hpp`):
```cpp
enum class FlowAction { None, CheckUpdates, InstallUpdate, Quit };
FlowAction options_activate(AppState& s);              // acts on s.optionsIndex
void apply_update_check(AppState& s, const UpdateCheck& result);
void handle_install_result(AppState& s, const BgftResult& result);
void apply_startup_check(AppState& s, const UpdateCheck& result); // badge only, no dialog
```
- `AppState` (in `ui/app.hpp`, extended here with `dialogIndex`, `userInitiatedCheck`, `installStarted`, `quitRequested`, `toast`).

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_flow.cpp
#include "harness.hpp"
#include "ui/flow.hpp"

TEST(options_activate_check_updates) {
  AppState s; s.optionsIndex = 0;
  CHECK(options_activate(s) == FlowAction::CheckUpdates);
}

TEST(options_activate_toggles_skip) {
  AppState s; s.optionsIndex = 1; bool before = s.config.skipUpdateCheck;
  CHECK(options_activate(s) == FlowAction::None);
  CHECK(s.config.skipUpdateCheck != before);
}

TEST(options_activate_exit) {
  AppState s; s.optionsIndex = 3;
  CHECK(options_activate(s) == FlowAction::Quit);
}

TEST(available_update_opens_dialog) {
  AppState s; UpdateCheck u; u.status = UpdateCheck::Status::Available; u.latest = {0,2,0};
  apply_update_check(s, u);
  CHECK(s.screen == Screen::UpdateDialog);
}

TEST(manual_required_does_not_open_dialog) {
  AppState s; s.screen = Screen::Options;
  UpdateCheck u; u.status = UpdateCheck::Status::ManualRequired; u.latest = {9,0,0};
  apply_update_check(s, u);
  CHECK(s.screen == Screen::Options);
  CHECK(s.toast.find("manual") != std::string::npos);
}

TEST(error_check_shows_toast) {
  AppState s; s.screen = Screen::Options;
  UpdateCheck u; u.status = UpdateCheck::Status::Error; u.error = "connection refused";
  apply_update_check(s, u);
  CHECK(s.toast.find("connection refused") != std::string::npos);
}

TEST(startup_check_never_opens_dialog) {
  AppState s; UpdateCheck u; u.status = UpdateCheck::Status::Available; u.latest = {0,2,0};
  apply_startup_check(s, u);
  CHECK(s.screen == Screen::Downloads);
}

TEST(successful_install_sets_started) {
  AppState s; handle_install_result(s, {true, 0, "install started"});
  CHECK(s.installStarted);
}

TEST(failed_install_shows_error) {
  AppState s; handle_install_result(s, {false, (int)0x80990039, "Insufficient storage"});
  CHECK(!s.installStarted);
  CHECK(s.toast.find("storage") != std::string::npos);
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `ui/flow.hpp: No such file`.

- [ ] **Step 3: Implement flow.hpp/cpp**

`options_activate`: 0 -> CheckUpdates (set `userInitiatedCheck = true`); 1 -> flip `skipUpdateCheck` (caller saves) -> None; 2 -> About (set toast with name/version/repo) -> None; 3 -> Quit (set `quitRequested = true`).
`apply_update_check`: Available -> screen UpdateDialog, dialogIndex 0; ManualRequired -> toast "Update required manually: ..."; Error -> toast with error; UpToDate -> toast "Already up to date".
`apply_startup_check`: only store `s.update`; if Available set toast "Update vX.Y.Z available".
`handle_install_result`: ok -> `installStarted = true`, toast "Installing in background - closing"; else toast message.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Wire into the UI**

In `app.cpp` loop: Options screen -> `options_activate` dispatch: CheckUpdates runs `check_for_update(app::kUpdateRepo, current, http)` (blocking with the 10 s HTTP timeouts) then `apply_update_check`; on startup if `!config.skipUpdateCheck` run the same check and `apply_startup_check`; ToggleSkip -> `config_save`. UpdateDialog: `[Update now]` -> `make_platform_bgft()(s.update.pkgUrl, s.update.pkgSize)` -> `handle_install_result`; if `installStarted`, draw a modal toast and quit after 3 seconds (SDL_Delay then break). Also add an `About` line display.

- [ ] **Step 6: Build and console-check (human partner)**

`make pkg`, install, verify: menu navigation, update check against the current release (up to date), and with an older build installed (see Task 12) the dialog + install.

- [ ] **Step 7: Commit**

```bash
git add src/ui/flow.hpp src/ui/flow.cpp tests/test_flow.cpp src/ui/app.cpp src/ui/app.hpp src/main.cpp
git commit -m "feat: update check and install flow wired into the UI"
```

---

### Task 11: CI release pipeline (GitHub Actions)

**Files:**
- Create: `.github/workflows/build.yml`, `tools/gen_update_manifest.sh`

**Interfaces:**
- Produces: on tag `vX.Y.Z`, a GitHub release with `pacman-vX.Y.Z.pkg` and `update.json` assets.

- [ ] **Step 1: Write the workflow**

`build.yml` on `push`/`tag`:
```yaml
name: build
on:
  push:
  workflow_dispatch:
jobs:
  pkg:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: OpenOrbis toolchain
        run: |
          mkdir -p "$HOME/orbis"
          curl -L -o /tmp/tc.tar.gz https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
          tar -xzf /tmp/tc.tar.gz -C "$HOME/orbis"
      - uses: actions/setup-dotnet@v4
        with: { dotnet-version: '8.0.x' }
      - name: LibOrbisPkg
        run: git clone --depth 1 https://github.com/OpenOrbis/LibOrbisPkg /tmp/LibOrbisPkg && dotnet build -c Release /tmp/LibOrbisPkg
      - name: Test
        run: make test
      - name: Build PKG
        run: make pkg
      - uses: actions/upload-artifact@v4
        with: { name: pkg, path: build/pacman.pkg }
      - name: Release
        if: startsWith(github.ref, 'refs/tags/v')
        env: { GH_TOKEN: '${{ github.token }}' }
        run: |
          TAG="${GITHUB_REF#refs/tags/}"
          cp build/pacman.pkg "pacman-$TAG.pkg"
          bash tools/gen_update_manifest.sh "$TAG" "pacman-$TAG.pkg" > update.json
          gh release create "$TAG" "pacman-$TAG.pkg" update.json --repo "$GITHUB_REPOSITORY" --generate-notes
```
Pin the LibOrbisPkg commit (replace `--depth 1` with checkout of a recorded commit) once it builds green locally.

- [ ] **Step 2: Write `tools/gen_update_manifest.sh`**

```bash
#!/usr/bin/env bash
set -euo pipefail
TAG="$1"; PKG="$2"
VER="${TAG#v}"
SIZE="$(stat -c%s "$PKG")"
REPO="${GITHUB_REPOSITORY:-notoriousnick04/pacman}"
printf '{"version":"%s","pkg":{"url":"https://github.com/%s/releases/download/%s/%s","size":%s}}\n' \
  "$VER" "$REPO" "$TAG" "$PKG" "$SIZE"
```

- [ ] **Step 3: Create and push the repo**

```bash
cd /home/anatolio/pacman
gh repo create notoriousnick04/pacman --public --source . --push
```

- [ ] **Step 4: Verify CI**

Push a commit; `gh run watch` (or `gh run list`). Expected: workflow green, artifact `pkg` downloadable.

- [ ] **Step 5: Cut the first release**

```bash
git tag v0.1.0 && git push origin v0.1.0
gh release view v0.1.0 --repo notoriousnick04/pacman
```
Expected: release with `pacman-v0.1.0.pkg` and `update.json`.

- [ ] **Step 6: Commit**

```bash
git add .github/workflows/build.yml tools/gen_update_manifest.sh
git commit -m "ci: build PKG and publish releases with update manifest"
```

---

### Task 12: Console end-to-end update verification + README

**Files:**
- Create: `README.md`

- [ ] **Step 1: Install the released v0.1.0 PKG on the console (human partner).**

- [ ] **Step 2: Cut a newer fake release to update to**

Bump `kVersion` to `0.1.1`, commit, tag `v0.1.1`, push. CI publishes `pacman-v0.1.1.pkg` + `update.json`.

- [ ] **Step 3: Verify the update on console (human partner)**

Launch Pacman v0.1.0 -> Options -> Check for updates -> dialog shows v0.1.1 -> Update now.
Expected: BGFT starts, app shows "Installing in background - closing" and exits; system notification downloads/installs; relaunch shows v0.1.1.
If BGFT refuses while the title is running: change the dialog copy to instruct closing the app first and re-test; record the result.

- [ ] **Step 4: Write `README.md`**

Sections: what it is, prerequisites (jailbroken PS4 + GoldHEN, public repo), build (`make ps4`, `make pkg`, `make test`), install, how updates work, troubleshooting (BGFT error codes), credits (DPI payload reference, LibOrbisPkg, ImGui, SDL2), disclaimer.

- [ ] **Step 5: Commit**

```bash
git add README.md
git commit -m "docs: README with build, install and update instructions"
```
