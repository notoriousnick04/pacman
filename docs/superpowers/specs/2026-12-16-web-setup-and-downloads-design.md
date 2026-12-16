# Web Setup + Downloads (M2) - Design

- **Date:** 2026-12-16
- **Status:** Draft, awaiting approval
- **Builds on:** `2026-12-15-ps4-pkg-store-design.md` (M1: shell + updater, shipped as v0.3.5)

## Intent and why

Typing API keys and long URLs with a controller is miserable. Instead, the
console shows a QR code; scanning it opens a small web page served by the PS4
itself, where the TorBox API key and PKG links are pasted from a phone or PC.
Submitted links are downloaded immediately on the console, and `.pkg` files
land in `/data/pkg/` ready for the system installer.

## Goals

- Options gains a `WEB SETUP` entry that shows a QR code plus the URL in text.
- The page (served on the LAN, port 8080) has: TorBox API key field (saved to
  config), a links textarea (one per line), and a read-only view of the queue.
- Submitting links queues them and **starts downloading immediately**
  (human partner's decision).
- A link is either downloaded directly (plain URL) or resolved through
  TorBox first (`createwebdownload` -> poll `mylist` -> `requestdl`), then
  downloaded.
- The downloads screen on the TV lists jobs: name, size, progress bar, state
  (`QUEUED`, `RESOLVING`, `DOWNLOADING`, `DONE`, `FAILED` + error).
- One transfer at a time; the queue is worked in order.
- `.pkg` downloads go to `/data/pkg/`; everything else to
  `/data/pacman/downloads/`.
- All parsing/state logic is platform-free and host-tested.

## Non-goals

- Installing the downloaded PKG automatically (the M1 finding stands: the
  console refuses the install service to sandboxed homebrew).
- Controlling the queue from the phone page (it is read-only there).
- Multiple simultaneous transfers, pause/resume.
- Downloading while the app is closed (background worker is a much bigger
  feature).

## Anti-goals

- Open web server without any access control.
- Blocking the UI thread on the network.
- Storing the TorBox key anywhere but the existing config file.

## Constraints

- PS4 runtime: musl sockets (`orbis/Net.h`), no browser on the console.
- The server only runs while the app runs; it is stopped on exit.
- TorBox API: Bearer token; `createwebdownload` is form-urlencoded and rate
  limited to 60/hour; `requestdl` links are valid ~3 hours; API envelopes are
  JSON (`{success, error, detail, data}`).
- Our HTTP client currently only does GET: it needs POST, custom headers, and
  unbounded (streamed) responses for large files.
- PS4 LAN IP via `sceNetCtlGetInfo(ORBIS_NET_CTL_INFO_IP_ADDRESS)`.

## Approaches considered

- **Web server: (A) hand-rolled vs (B) vendored `cpp-httplib`.** Chosen: **A** -
  it is two routes, and request/form parsing becomes host-tested core code in
  the project's existing style; `cpp-httplib` adds a large dependency for a
  tiny surface.
- **QR encoding: vendor nayuki `qrcodegen` (MIT, ~700 lines) and draw the
  modules with our own renderer.** No realistic alternative; generating the
  image elsewhere would defeat the point.
- **TorBox handling: (A) resolve inline in the download worker vs (B) a
  separate resolver thread.** Chosen: **A** - one worker that moves a job
  through `RESOLVING -> DOWNLOADING`, keeping state transitions and the
  queue simple (one job active at a time).

## Decisions

- Human partner: links start downloading immediately; no confirmation on TV.
- Human partner: the QR page is where debrid keys and links are handled.
- My call: hand-rolled server, bound to `0.0.0.0:8080`.
- My call: the QR URL carries a random token (`http://<ip>:8080/<token>/`); the
  server rejects other paths with 403. Prevents random LAN devices from
  pushing downloads.
- My call: one active transfer; `requestdl` per file; TorBox polling every 3 s
  with a timeout of ~5 min before the job fails.
- My call: queue is in memory only for this milestone (survives screen changes,
  not app restarts).
- My call: direct links and TorBox links can be mixed in one submission; a
  link with no TorBox key set and not a direct file URL fails with a clear
  message.

## How it fits together

```
phone browser ──HTTP──▶ ps4_server (thread) ──▶ queue.submit(links, key)
                                                  │
TV UI ◀── shared queue state (mutex) ◀── download_worker (thread)
                                          │  resolve via torbox
                                          ▼
                                       http download ──▶ /data/pkg | /data/pacman/downloads
```

New/changed modules:

- `src/core/http.hpp` - add `HttpRequestFn` (method, url, headers, body,
  file sink) alongside the existing GET helper.
- `src/core/web_form.hpp` - HTTP request-line/header parsing and
  `application/x-www-form-urlencoded` parsing/serializing (host-tested).
- `src/core/torbox.hpp` - URL builders and tolerant JSON response parsing for
  `createwebdownload`, `mylist`, `requestdl` (host-tested).
- `src/core/download_queue.hpp` - `DownloadJob` struct, queue operations and
  state transitions (host-tested).
- `src/platform/ps4/ps4_server.cpp` - socket accept loop, request read,
  response write; dispatches to core parsers.
- `src/platform/ps4/ps4_worker.cpp` - the download/resolve worker thread.
- `src/ui/app.cpp` - `WEB SETUP` screen with QR, downloads list with progress.
- `third_party/qrcodegen/` - vendored QR encoder.

Web page: a single retro-styled HTML page, dark background, pixel font, two
forms (key, links), and a queue table refreshed by meta refresh (no JS needed;
keep it simple and robust).

## Settled after builder review (my calls)

1. **Link routing:** URLs whose path ends in `.pkg` are downloaded directly;
   `magnet:` / `.torrent` links fail with "torrents not supported yet"; every
   other http(s) link goes through TorBox webdl when a key is configured, and
   is attempted directly otherwise.
2. **TorBox items with several files:** one job per submitted link; the job
   downloads its files sequentially; `requestdl` is requested per file right
   before its transfer (links expire ~3 h); the job's size and progress
   aggregate its files.
3. **Filenames and collisions:** sanitized basename for direct links, the
   `mylist` file name for TorBox; an existing name gets a ` (1)`, ` (2)`...
   suffix. Transfers write `<name>.part` and rename on success, so a partial
   file never looks installable; a cancelled job deletes its `.part`.
   `.pkg` (case-insensitive) goes to `/data/pkg/`, everything else to
   `/data/pacman/downloads/`.
4. **API key flow:** the saved key (config) is used when links are submitted
   and captured by each job; the page shows only whether a key is set, never
   the key itself.
5. **Quitting during a transfer:** the worker receives a cancel flag, the app
   waits for it to stop, the partial file is deleted, and the in-memory queue
   is discarded.

## What is left to the builder

- Exact HTML/CSS and page layout.
- TorBox polling cadence details and error text mapping.
- Socket details (non-blocking accept vs blocking thread; SO_REUSEADDR).
- How progress is shared with the UI (atomics per job).
