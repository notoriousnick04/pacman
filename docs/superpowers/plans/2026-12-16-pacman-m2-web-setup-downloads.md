# Pacman M2 (Web Setup + Downloads) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Options → WEB SETUP shows a QR code; the phone page it opens accepts the TorBox API key and PKG links; the PS4 resolves and downloads them immediately, with progress on the TV and the page.

**Architecture:** A tiny HTTP server (own sockets implementation) and a download worker run as threads inside the PS4 app. All parsing, TorBox protocol shapes, queue state and page rendering live in platform-free `src/core` modules that are unit-tested on the host; the platform layers only move bytes. The UI keeps its single-window ImGui loop and draws the queue plus the QR overlay.

**Tech Stack:** C++17, OpenOrbis toolchain, SDL2, ImGui, cJSON, nayuki `qrcodegen` (MIT), musl BSD sockets, TorBox API v1.

**Spec:** `docs/superpowers/specs/2026-12-16-web-setup-and-downloads-design.md`

## Global Constraints

- Web server: `0.0.0.0:8080`, only while the app runs; URL carries a random 8-hex token: `http://<ip>:8080/<token>/`; any other path → 403.
- One transfer at a time; the queue is worked in order; queue is memory-only.
- `.pkg` (case-insensitive) → `/data/pkg/`, everything else → `/data/pacman/downloads/`.
- Transfers write `<name>.part` then rename on success; cancelled/failed transfers delete the `.part`.
- TorBox: `Authorization: Bearer <key>`; `createwebdownload` is form-urlencoded (60/hour); `requestdl` is fetched per file right before its transfer; poll `mylist` every 3 s with a 5-minute timeout.
- The key is captured by each job at submission; the page never echoes the key.
- The HTTP client must support POST, custom headers, and cancel-aware streaming downloads.
- TorBox and our HTTP responses are bounded (< 1 MiB for API replies); API replies are JSON envelopes `{success, error, detail, data}`.
- All UI text is uppercase pixel font; existing crash/log behavior is kept.

## Review Focus

- **Phone submits with no key / a bad key:** the job fails with a clear message; nothing crashes.
- **TorBox item never becomes downloadable:** poll times out after ~5 min → job FAILED with a message, never stuck in RESOLVING forever.
- **Hostile HTTP input** (huge header, garbage request, wrong token): 400/403 and the server keeps serving; no buffer overflow.
- **Name collision / partial file:** an existing good PKG is never overwritten and a `.part` never looks installable.
- **Quit or crash mid-transfer:** the partial file is deleted and the next launch starts clean.

---

### Task 1: HTTP client - POST, headers, cancel-aware download

**Files:**
- Modify: `src/core/http.hpp`, `src/platform/ps4/ps4_http.cpp`, `src/platform/host/host_http.cpp`

**Interfaces:**
- Produces:
```cpp
struct HttpRequestOptions {
  std::string method = "GET";
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};
using HttpRequestFn = std::function<HttpResult(const std::string& url, const HttpRequestOptions& opts)>;
HttpRequestFn make_platform_request(const std::string& caBundlePath, bool insecure);

using CancelFn = std::function<bool()>;
using HttpDownloadFn = std::function<HttpDownloadResult(const std::string& url, const std::string& destPath,
                                                        const DownloadProgressFn& progress, const CancelFn& cancel)>;
HttpDownloadFn make_platform_download(const std::string& caBundlePath, bool insecure);
```

- [ ] **Step 1: Extend `http.hpp`** with the types above (keep `HttpGetFn`).

- [ ] **Step 2: Generalize the PS4 implementation**

`open_request` takes `const HttpRequestOptions&`:
- method: `opts.method == "POST" ? ORBIS_METHOD_POST : ORBIS_METHOD_GET` (from `orbis/_types/http.h` `OrbisMethods`);
- after `sceHttpCreateRequestWithURL`, add each header with `sceHttpAddRequestHeader(req, name, value, 0)`;
- `sceHttpSendRequest(req, opts.body.empty() ? nullptr : opts.body.data(), opts.body.size())`.
`make_platform_request` returns a lambda running the request and reading the bounded body (existing GET helper can delegate to it).
The download loop checks `cancel()` after every chunk: if true, close the file, `remove(destPath)`, set `error = "cancelled"`, and return.

- [ ] **Step 3: Host stubs** for `make_platform_request` (error result) and the new download signature.

- [ ] **Step 4: Update callers** (`src/ui/app.cpp` passes an empty `CancelFn{}`).

- [ ] **Step 5: Build both targets**

Run: `make test && make ps4`
Expected: both succeed.

- [ ] **Step 6: Commit**

```bash
git add src/core/http.hpp src/platform src/ui/app.cpp
git commit -m "feat: HTTP POST, custom headers and cancellable downloads"
```

---

### Task 2: Request-head and form parsing

**Files:**
- Create: `src/core/web_form.hpp`, `src/core/web_form.cpp`, `tests/test_web_form.cpp`

**Interfaces:**
- Produces:
```cpp
struct HttpRequestHead {
  std::string method;
  std::string path;
  std::map<std::string, std::string> headers;  // keys lower-case
};
bool parse_request_head(const std::string& raw, HttpRequestHead& out);
std::map<std::string, std::string> parse_urlencoded(const std::string& body);
std::string urlencode(const std::string& value);
std::string html_escape(const std::string& value);
```

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_web_form.cpp
#include "harness.hpp"
#include "core/web_form.hpp"

TEST(parses_request_head) {
  HttpRequestHead head;
  CHECK(parse_request_head("POST /ab12/submit-links HTTP/1.1\r\nHost: ps4\r\nContent-Length: 5\r\n\r\n", head));
  CHECK_EQ(head.method, std::string("POST"));
  CHECK_EQ(head.path, std::string("/ab12/submit-links"));
  CHECK_EQ(head.headers["content-length"], std::string("5"));
}

TEST(rejects_garbage_request) {
  HttpRequestHead head;
  CHECK(!parse_request_head("hello", head));
  CHECK(!parse_request_head("GET\r\n\r\n", head));
}

TEST(parses_urlencoded_form) {
  auto fields = parse_urlencoded("key=abc&links=https%3A%2F%2Fx%2Fa.pkg%0Ahttps%3A%2F%2Fx%2Fb.pkg");
  CHECK_EQ(fields["key"], std::string("abc"));
  CHECK(fields["links"].find("https://x/a.pkg\nhttps://x/b.pkg") == 0);
}

TEST(urlencode_round_trip) {
  CHECK_EQ(parse_urlencoded("v=" + urlencode("a b&c=d"))["v"], std::string("a b&c=d"));
}

TEST(escapes_html) {
  CHECK_EQ(html_escape("<b>&\"'</b>"), std::string("&lt;b&gt;&amp;&quot;&#39;&lt;/b&gt;"));
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/web_form.hpp: No such file`.

- [ ] **Step 3: Implement `web_form.hpp` / `web_form.cpp`**

Request line: exactly three space-separated tokens before CRLF; headers `name: value` until an empty line; header names lower-cased; tolerate LF-only line endings. `parse_urlencoded`: split on `&`, then first `=`, percent-decode (`%XX`, `+` as space). `html_escape`: `& < > " '`.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/web_form.hpp src/core/web_form.cpp tests/test_web_form.cpp
git commit -m "feat: HTTP request and form parsing"
```

---

### Task 3: Web page rendering

**Files:**
- Create: `src/core/web_page.hpp`, `src/core/web_page.cpp`, `tests/test_web_page.cpp`

**Interfaces:**
- Consumes: `html_escape` (Task 2).
- Produces:
```cpp
std::string render_page(const std::string& token, bool key_set, const std::string& queue_rows_html);
```

- [ ] **Step 1: Write the failing test**

```cpp
// tests/test_web_page.cpp
#include "harness.hpp"
#include "core/web_page.hpp"

TEST(page_has_tokenized_forms) {
  std::string page = render_page("ab12cd34", true, "<tr><td>job</td></tr>");
  CHECK(page.find("action=\"/ab12cd34/submit-key\"") != std::string::npos);
  CHECK(page.find("action=\"/ab12cd34/submit-links\"") != std::string::npos);
  CHECK(page.find("KEY IS SET") != std::string::npos);
  CHECK(page.find("<tr><td>job</td></tr>") != std::string::npos);
}

TEST(page_says_when_key_missing) {
  CHECK(render_page("t", false, "").find("NO KEY SET") != std::string::npos);
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/web_page.hpp: No such file`.

- [ ] **Step 3: Implement `render_page`**

One HTML document: dark background, pixel-ish monospace font stack, yellow headings, two forms (`key` text input; `links` textarea named `links`), a queue table (`<table>` + `queue_rows_html`), a short help line (`/data/pkg` install note). Escape nothing from `queue_rows_html` (it is built by the server with `html_escape` already).

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/web_page.hpp src/core/web_page.cpp tests/test_web_page.cpp
git commit -m "feat: web setup page rendering"
```

---

### Task 4: TorBox API shapes

**Files:**
- Create: `src/core/torbox.hpp`, `src/core/torbox.cpp`, `tests/test_torbox.cpp`

**Interfaces:**
- Produces:
```cpp
struct TorBoxFile { long id = 0; std::string name; unsigned long size = 0; };
struct TorBoxList { std::string state; std::vector<TorBoxFile> files; unsigned long total_size = 0; };

const char* torbox_base();  // "https://api.torbox.app/v1/api"
std::string torbox_create_body(const std::string& link);  // "link=<urlencode(link)>"

bool torbox_parse_create(const std::string& json, long& web_id, std::string& error);
bool torbox_parse_mylist(const std::string& json, long web_id, TorBoxList& out, std::string& error);
bool torbox_parse_requestdl(const std::string& json, std::string& url, std::string& error);
bool torbox_files_ready(const TorBoxList& list);
```

- [ ] **Step 1: Pin the response schema**

Fetch `https://api.torbox.app/openapi.json`, search for `webdl/createwebdownload`, `webdl/mylist`, `webdl/requestdl` response schemas, and record the exact field names in a comment at the top of `torbox.cpp`. Parsers are tolerant (find fields by name anywhere under `data`), but the fixture below must reflect what the schema says.

- [ ] **Step 2: Write the failing tests**

```cpp
// tests/test_torbox.cpp
#include "harness.hpp"
#include "core/torbox.hpp"

static const char* kCreateOk = R"({"success":true,"error":null,"detail":"","data":{"webdownload_id":77}})";
static const char* kMylistOk = R"({"success":true,"error":null,"data":[
  {"id":76,"name":"other","download_state":"downloading","files":[]},
  {"id":77,"name":"pacman.pkg","download_state":"completed","files":[
    {"id":5,"name":"pacman.pkg","size":100},{"id":6,"name":"dlc.pkg","size":50}]}]})";
static const char* kRequestdlOk = R"({"success":true,"error":null,"data":"https://cdn.torbox.app/x?token=1"})";

TEST(parses_create_id) {
  long id = 0; std::string err;
  CHECK(torbox_parse_create(kCreateOk, id, err));
  CHECK_EQ(id, 77L);
}

TEST(create_error_message) {
  long id = 0; std::string err;
  CHECK(!torbox_parse_create(R"({"success":false,"error":"BAD_TOKEN","detail":"bad key"})", id, err));
  CHECK(err.find("bad key") != std::string::npos);
}

TEST(parses_mylist_item_and_files) {
  TorBoxList list; std::string err;
  CHECK(torbox_parse_mylist(kMylistOk, 77, list, err));
  CHECK_EQ(list.files.size(), size_t(2));
  CHECK_EQ(list.files[1].name, std::string("dlc.pkg"));
  CHECK_EQ(list.total_size, 150ul);
  CHECK(torbox_files_ready(list));
}

TEST(list_not_ready_while_downloading) {
  TorBoxList list; std::string err;
  CHECK(torbox_parse_mylist(R"({"success":true,"data":[{"id":77,"download_state":"downloading","files":[]}]})", 77, list, err));
  CHECK(!torbox_files_ready(list));
}

TEST(parses_requestdl_url) {
  std::string url, err;
  CHECK(torbox_parse_requestdl(kRequestdlOk, url, err));
  CHECK_EQ(url, std::string("https://cdn.torbox.app/x?token=1"));
}
```

- [ ] **Step 3: Run to see it fail**

Run: `make test`
Expected: compile error, `core/torbox.hpp: No such file`.

- [ ] **Step 4: Implement `torbox.hpp` / `torbox.cpp`** using cJSON; envelope helper reads `success` (bool), `error`, `detail`; `data` searched with a small recursive finder `cJSON* find_key(cJSON* node, const char* key)`.
  `torbox_files_ready`: state (lower-cased) contains `complete` or `finish`, or is `uploaded`, and files are non-empty.

- [ ] **Step 5: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 6: Commit**

```bash
git add src/core/torbox.hpp src/core/torbox.cpp tests/test_torbox.cpp
git commit -m "feat: TorBox API response parsing"
```

---

### Task 5: Download queue model

**Files:**
- Create: `src/core/download_queue.hpp`, `src/core/download_queue.cpp`, `tests/test_download_queue.cpp`

**Interfaces:**
- Produces:
```cpp
enum class JobState { Queued, Resolving, Downloading, Done, Failed };
const char* job_state_name(JobState state);

struct DownloadJob {
  int id = 0;
  std::string source_url;
  std::string display_name;
  std::string save_path;
  unsigned long total_bytes = 0;
  unsigned long done_bytes = 0;
  JobState state = JobState::Queued;
  std::string error;
  std::string torbox_key;
};

std::string filename_from_url(const std::string& url);  // sanitized, default "download.bin"
bool is_package_filename(const std::string& name);      // case-insensitive ".pkg"
std::string unique_path(const std::string& dir, const std::string& name,
                        const std::function<bool(const std::string&)>& exists);

class DownloadQueue {
 public:
  DownloadQueue(std::string pkg_dir, std::string downloads_dir);
  int submit(const std::string& source_url, const std::string& torbox_key);
  std::vector<DownloadJob> snapshot() const;
  bool next_queued(DownloadJob& out);  // in order; marks the job Resolving
  void update(int id, const std::function<void(DownloadJob&)>& fn);
  void cancel();
  bool cancelled() const;
 private:
  /* mutex + vector + next id + atomic cancel */
};
```

- [ ] **Step 1: Write the failing tests**

```cpp
// tests/test_download_queue.cpp
#include "harness.hpp"
#include "core/download_queue.hpp"
#include <filesystem>

TEST(filename_from_url_cases) {
  CHECK_EQ(filename_from_url("https://x/a/b%20c.pkg?token=1"), std::string("b c.pkg"));
  CHECK_EQ(filename_from_url("https://x/"), std::string("download.bin"));
  CHECK_EQ(filename_from_url("https://x/a/..%2Fevil"), std::string("evil"));
}

TEST(package_detection) {
  CHECK(is_package_filename("GAME.PKG"));
  CHECK(!is_package_filename("game.zip"));
}

TEST(unique_path_suffixes) {
  std::set<std::string> taken = {"/d/a.pkg", "/d/a (1).pkg"};
  auto exists = [&](const std::string& p) { return taken.count(p) != 0; };
  CHECK_EQ(unique_path("/d", "a.pkg", exists), std::string("/d/a (2).pkg"));
}

TEST(submit_routes_and_numbers) {
  DownloadQueue q("/data/pkg", "/data/pacman/downloads");
  int first = q.submit("https://x/game.pkg", "key");
  int second = q.submit("https://x/other.zip", "");
  CHECK_EQ(first + 1, second);
  auto jobs = q.snapshot();
  CHECK(jobs[0].save_path.find("/data/pkg/") == 0);
  CHECK(jobs[1].save_path.find("/data/pacman/downloads/") == 0);
  CHECK_EQ(jobs[0].torbox_key, std::string("key"));
}

TEST(next_queued_in_order) {
  DownloadQueue q("/p", "/d");
  q.submit("https://x/1.pkg", "");
  q.submit("https://x/2.pkg", "");
  DownloadJob job;
  CHECK(q.next_queued(job));
  CHECK_EQ(job.display_name, std::string("1.pkg"));
  CHECK(job.state == JobState::Resolving);
  CHECK(q.next_queued(job));
  CHECK_EQ(job.display_name, std::string("2.pkg"));
  CHECK(!q.next_queued(job));
}

TEST(update_and_cancel) {
  DownloadQueue q("/p", "/d");
  int id = q.submit("https://x/1.pkg", "");
  q.update(id, [](DownloadJob& j) { j.state = JobState::Downloading; j.done_bytes = 10; });
  CHECK(q.snapshot()[0].done_bytes == 10);
  CHECK(!q.cancelled());
  q.cancel();
  CHECK(q.cancelled());
}
```

- [ ] **Step 2: Run to see it fail**

Run: `make test`
Expected: compile error, `core/download_queue.hpp: No such file`.

- [ ] **Step 3: Implement `download_queue.hpp` / `download_queue.cpp`**

`filename_from_url`: strip query/fragment, take the last path segment, percent-decode, reduce to the basename (`..` segments resolved by keeping only the final component), map to `download.bin` when empty, replace characters outside `[A-Za-z0-9._ -]` with `_`.
`unique_path`: `name`, then `stem (n).ext` for n = 1.. until `exists` is false.
`DownloadQueue`: `std::mutex`, `std::vector<DownloadJob>`, `std::atomic<bool> cancel_`; `submit` routes by `is_package_filename`, picks a unique path with a file-existence predicate (`std::filesystem::exists`), stores the key; `next_queued` scans for `Queued`, flips it to `Resolving`, returns a copy.

- [ ] **Step 4: Run tests**

Run: `make test`
Expected: `[ ALL PASSED ]`.

- [ ] **Step 5: Commit**

```bash
git add src/core/download_queue.hpp src/core/download_queue.cpp tests/test_download_queue.cpp
git commit -m "feat: download queue model"
```

---

### Task 6: Web server on the console

**Files:**
- Create: `src/platform/ps4/ps4_server.hpp`, `src/platform/ps4/ps4_server.cpp`
- Modify: `Makefile` (link `-lSceNetCtl` already present; nothing if so)

**Interfaces:**
- Consumes: `parse_request_head`, `parse_urlencoded` (Task 2), `render_page` (Task 3).
- Produces:
```cpp
struct WebSetupHandlers {
  std::function<void(const std::string& key)> set_key;
  std::function<void(const std::string& links)> submit_links;
  std::function<bool()> key_set;
  std::function<std::string()> queue_rows_html;
};
bool start_web_server(uint16_t port, const std::string& token, WebSetupHandlers handlers, std::string& error);
void stop_web_server();
std::string local_ip_address();  // "" when unavailable
```

- [ ] **Step 1: Implement `local_ip_address`**

`sceNetCtlInit()` then `sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS, &info)`; the address is `info.ip_address` (char array). Return "" on any error.

- [ ] **Step 2: Implement the server**

- Thread `g_server_thread`, `std::atomic<bool> g_stop`, int `g_listen_fd`.
- Listen: `socket(AF_INET, SOCK_STREAM, 0)`, `SO_REUSEADDR`, bind `INADDR_ANY:port`, `listen(4)`, `fcntl(O_NONBLOCK)`.
- Loop: `poll` 250 ms; on accept: read request head up to 16 KiB until `\r\n\r\n`; parse (Task 2); if `content-length` > 0 read that many bytes (cap 64 KiB) as body; dispatch; close client fd.
- Routes (token `T`): `GET /T/` → 200 page; `POST /T/submit-key` → `set_key(fields["key"])`; `POST /T/submit-links` → `submit_links(fields["links"])`; both answer `303 See Other` with `Location: /T/`. Anything else → 403.
- Responses: status line, `Content-Type: text/html; charset=utf-8`, `Content-Length`, `Connection: close`.

- [ ] **Step 3: Build**

Run: `make ps4`
Expected: links.

- [ ] **Step 4: Commit**

```bash
git add src/platform/ps4/ps4_server.hpp src/platform/ps4/ps4_server.cpp
git commit -m "feat: LAN web server for setup and link submission"
```

---

### Task 7: Download worker (resolve + transfer)

**Files:**
- Create: `src/platform/ps4/ps4_worker.hpp`, `src/platform/ps4/ps4_worker.cpp`

**Interfaces:**
- Consumes: `DownloadQueue` (Task 5), `HttpRequestFn`, `HttpDownloadFn` (Task 1), TorBox parsers (Task 4).
- Produces:
```cpp
bool start_worker(DownloadQueue& queue, HttpRequestFn request, HttpDownloadFn download,
                  std::string ca_bundle_path, bool insecure);
void stop_worker();  // requests cancel and joins
```

- [ ] **Step 1: Implement the worker loop**

Thread loop until `queue.cancelled()`:
- `DownloadJob job; if (!queue.next_queued(job)) { SDL_Delay(200); continue; }`
- `magnet:`/`.torrent` source → fail "torrents are not supported yet".
- `.pkg` source or empty `torbox_key` → direct transfer.
- else TorBox: `POST {base}/webdl/createwebdownload` with header `Authorization: Bearer <key>` and body `torbox_create_body(job.source_url)`; parse `web_id`; poll `GET {base}/webdl/mylist?id=<web_id>` every 3 s up to 5 min; on ready, for each file `GET {base}/webdl/requestdl?web_id=<id>&file_id=<fid>` and transfer that URL.
- Transfer: `queue.update(id, Downloading, total); download(url, save_path + ".part", progress_cb, [&]{ return queue.cancelled(); })`; progress updates `done_bytes`; on success `rename(part, save_path)` and mark Done; on failure remove the part and mark Failed with the message.
- Every state change is logged with `app_log`.

- [ ] **Step 2: Build**

Run: `make ps4`
Expected: links.

- [ ] **Step 3: Commit**

```bash
git add src/platform/ps4/ps4_worker.hpp src/platform/ps4/ps4_worker.cpp
git commit -m "feat: background resolve and download worker"
```

---

### Task 8: QR code and UI (web setup screen, downloads list)

**Files:**
- Create: `third_party/qrcodegen/qrcodegen.hpp`, `third_party/qrcodegen/qrcodegen.cpp`, `src/ui/qr.hpp`, `src/ui/qr.cpp`
- Modify: `Makefile` (compile qrcodegen), `src/ui/app.hpp`, `src/ui/app.cpp`, `src/ui/flow.hpp`, `src/ui/flow.cpp`, `tests/test_flow.cpp`

**Interfaces:**
- Consumes: `DownloadQueue::snapshot` (Task 5).
- Produces:
```cpp
void draw_qr(ImDrawList* dl, const std::string& text, ImVec2 top_left, float size, ImU32 fg, ImU32 bg);
```
`Screen` gains `WebSetup`; `AppState` gains `std::string web_token; std::string web_url;` and `const DownloadQueue* queue;` (UI reads a snapshot each frame). `kOptionsCount` becomes 4 with `WEB SETUP` at index 1.

- [ ] **Step 1: Vendor qrcodegen**

Copy `qrcodegen.hpp`/`qrcodegen.cpp` from the nayuki repository (`cpp/`), MIT header kept.

- [ ] **Step 2: Implement `draw_qr`**

`qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM)`; module size = `size / qr.getSize()`; for each dark module `dl->AddRectFilled`.

- [ ] **Step 3: UI changes**

- Options list: `{"CHECK FOR UPDATES", "WEB SETUP", "SKIP CHECK ON STARTUP", "ABOUT"}`; `flow.cpp` maps index 1 to a new `FlowAction::OpenWebSetup` (and index toggling shifts: skip is 2, about is 3).
- `Screen::WebSetup`: full-screen overlay panel, QR at ~520 px, the URL in text under it, `CIRCLE: BACK`.
- Downloads list in the content panel: for each job a row with name, `job_state_name`, and a progress bar (`done_bytes/total_bytes` as filled rects; indeterminate bar when total is 0 and state is Resolving/Downloading), error text in red when Failed.
- `handle_input`: `WebSetup` → back returns to Options; `OpenWebSetup` action enters it.

- [ ] **Step 4: Update flow tests**

`options_activate_check_updates` stays index 0; `toggles_skip` moves to index 2; `about` to index 3; add `options_activate_web_setup` expecting `FlowAction::OpenWebSetup`.

- [ ] **Step 5: Run tests and build**

Run: `make test && make ps4`
Expected: `[ ALL PASSED ]` and a linked ELF.

- [ ] **Step 6: Commit**

```bash
git add third_party/qrcodegen src/ui tests/test_flow.cpp Makefile
git commit -m "feat: QR code, web setup screen and downloads list"
```

---

### Task 9: Wiring in the app

**Files:**
- Modify: `src/ui/app.cpp`

**Interfaces:**
- Consumes: everything above.

- [ ] **Step 1: Start services**

In `run_app`, after config load:
- generate `web_token`: `snprintf("%08x", (unsigned)(SDL_GetTicks() ^ (uintptr_t)&state))`;
- `web_url = "http://" + local_ip_address() + ":8080/" + web_token + "/"`;
- build `WebSetupHandlers`: `set_key` updates `state.config.torboxApiKey` and saves config; `submit_links` splits on newlines, trims, and calls `queue.submit(line, state.config.torboxApiKey)` for each non-empty line; `key_set` returns whether the key is non-empty; `queue_rows_html` builds escaped `<tr>` rows from a snapshot;
- `start_web_server(8080, web_token, handlers, error)` - on failure show the error in a toast but keep running;
- `start_worker(queue, request, download, ca_bundle, insecure)`.

- [ ] **Step 2: Stop services**

Before the existing shutdown block: `stop_worker(); stop_web_server();` and log each.

- [ ] **Step 3: Build**

Run: `make test && make ps4 && make pkg`
Expected: all succeed.

- [ ] **Step 4: Commit**

```bash
git add src/ui/app.cpp
git commit -m "feat: run web server and download worker with the app"
```

---

### Task 10: Console verification + README

- [ ] **Step 1: Console check (human partner)**

Install the PKG, open WEB SETUP, scan the QR with a phone, open the page, save the TorBox key, paste one direct `.pkg` link and one TorBox-supported link, watch both appear and download on the TV, and confirm the `.pkg` lands in `/data/pkg/` via FTP. Then quit mid-transfer and confirm the `.part` file is gone.

- [ ] **Step 2: README**

Document: WEB SETUP QR flow, the page's fields, where downloads land, that installs stay manual (`Debug Settings → Package Installer`), and the TorBox key storage.

- [ ] **Step 3: Commit**

```bash
git add README.md
git commit -m "docs: web setup and download flow"
```
