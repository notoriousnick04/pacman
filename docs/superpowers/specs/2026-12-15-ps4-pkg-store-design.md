# PKG Store for PS4 - Design

- **Date:** 2026-12-15
- **Status:** Draft, awaiting human approval
- **Working title:** Pacman (chosen by the human partner)
- **Release repo:** `notoriousnick04/pacman` (public - the updater fetches it unauthenticated)
- **Target:** PS4 firmware 12.00 with GoldHEN

## Intent and why

A private-use PKG store and downloader that runs *on the PS4 itself* as homebrew,
packaged as a fake-signed PKG. It is modeled on DirectPackageInstaller (DPI) and
Super Simple Package Installer (SSPI) but is our own app: a downloads-only main
screen, an options menu, self-update from GitHub, and (later) link fetching
through debrid services such as TorBox.

The first milestone is deliberately small: the app shell (downloads screen +
options menu) and the self-updater. Everything else grows around that.

## Goals

- Runs on a jailbroken PS4 (GoldHEN/HEN) as an installed homebrew PKG.
- Main screen shows *only* downloads (a list; empty state in M1).
- Options menu with: check for updates, skip-update-on-startup toggle, about, exit.
- Updater checks GitHub Releases, compares versions, and installs the new PKG
  through the console's own installer (BGFT), then the app exits and the user
  relaunches.
- Build reproducible on Linux with the OpenOrbis toolchain; PKG produced by CI
  and attached to GitHub releases.
- Host-side unit tests for pure logic (version compare, JSON/config parsing)
  that run without a PS4.

## Non-goals (for now)

- TorBox / debrid integration, download queue, resume, segmented downloads
  (milestone 2+).
- A catalog / store browsing UI (milestone 3; M1 has no catalog).
- Android/Windows/macOS companions - the console is the only client.
- Piracy index or content distribution: the app is a frontend for links the
  user supplies.

## Anti-goals

- A Windows-side helper app. The updater and everything else lives on the PS4.
- Depending on an external updater program.
- Shipping a runtime the user must install separately (no .NET-style dependency).

## Constraints

- Orbis OS (FreeBSD-based); no .NET, no Electron. Native code only.
- Fake-signed PKG; requires GoldHEN/HEN to install. Title ID and content ID must
  stay stable across versions so the updater installs *over* the app.
- PKG install API is the BGFT/AppInstUtil pipeline (`libSceBgft.sprx`,
  `libSceAppInstUtil.sprx`), as DPI's payload does.
- OpenOrbis is the only open toolchain; SDL2 port is pinned to 2.0.x.
- No PS4 available on the development machine - on-console testing is done by
  the human partner. Host tests and build checks run here.
- Writable app data lives under `/data/pkgstore/`; app files are read-only.

## Approaches considered

- **A. C11 + SDL2 + hand-drawn UI.** Most reliable, zero UI framework risk,
  but lists/menus/scrolling are all manual.
- **B. C++ + SDL2 + ImGui (SDL_Renderer2 backend).** Polished UI fast; no
  OpenGL-on-PS4 dependency because ImGui has a native SDL_Renderer backend.
- **C. C# + Mono + OrbisGL** (marcussacana's stack). Highest-level UI but the
  most niche runtime path and hardest to debug.

**Chosen: B.** Best looks per unit of work, and falling back to A is painless if
ImGui integration fights us.

## Architecture

```
main.cpp            bootstrap: SDL2 (video, events, joystick), ImGui init, config load
ui/                 ImGui screens: DownloadsScreen, OptionsMenu, UpdateDialog, Toast
core/config.*       config.json load/save (/data/pkgstore/config.json), defaults
core/version.*      APP_VERSION, semver parse + compare (unit tested)
core/update.*       GitHub release check, asset selection, BGFT install trigger
core/bgft.*         dlopen libSceBgft/libSceAppInstUtil wrappers
core/paths.*        app data dirs, ensure-exists helpers
third_party/        imgui, cjson, stb (vendored)
platform/           PS4-specific glue; host stubs for tests
```

Data flow for M1: `main` loads config -> `DownloadsScreen` renders (empty list) ->
input opens `OptionsMenu` -> "Check for updates" calls `update_check()` -> on newer
version shows `UpdateDialog` -> confirm calls `update_install()` (BGFT) -> app exits.

### UI sketch (M1)

```
+------------------------------------------------------+
| PKG Store                                  v0.1.0    |
+------------------------------------------------------+
|                                                      |
|    No downloads yet.                                 |
|    Pasting PKG links arrives in v0.2.                 |
|                                                      |
+------------------------------------------------------+
| Cross: select    Circle: back    Options: menu        |
+------------------------------------------------------+
```

Options overlay:

```
+---------------- Options ----------------+
|  Check for updates                      |
|  Skip check on startup            [ ]    |
|  About                                  |
|  Exit                                   |
+-----------------------------------------+
```

Update dialog: "New version v0.2.0 available (you have v0.1.0)."
with `[Update now]` / `[Later]`.

### Input

- DPAD/stick: navigate. Cross: confirm. Circle: back. Triangle or Options
  button: open options menu.
- Read via SDL joystick events; keyboard fallback (arrows/Enter/Esc) for dev.
- A thin `InputState` struct maps both to the same actions.

### Config (`/data/pkgstore/config.json`)

```json
{
  "skipUpdateCheck": false,
  "updateRepo": "OWNER/REPO",
  "torboxApiKey": ""
}
```

- `updateRepo` lets the human partner point the updater without a rebuild.
- Defaults are compiled in; unknown keys are ignored; a corrupt file is backed
  up as `config.json.bak` and recreated.

## Updater (the M1 centerpiece)

1. **Check.** `GET https://api.github.com/repos/{updateRepo}/releases/latest`
   over libSceHttp/libSceSsl, parse with cJSON. Read `tag_name` (e.g. `v0.2.0`)
   and find an asset whose name ends with `.pkg`.
2. **Compare.** Semver compare against `APP_VERSION`. Also respect a
   `brokenupdater` style guard: if the release body contains
   `min-updater: x.y.z` and we are older, tell the user to update manually.
3. **Prompt.** Show the update dialog with versions.
4. **Install.** Register a BGFT download task with the asset URL
   (`sceBgftServiceDownloadRegisterTask` then `...DownloadStartTask`, call
   sequence ported from DPI's payload). The debug variant
   (`sceBgftServiceIntDebugDownloadRegisterPkg`) is resolved with `dlsym` and
   used only if present - it does not exist on a normal HEN'd retail console,
   so it is never assumed. The console downloads and installs the PKG itself -
   no double disk usage, progress shown by the system.
5. **Exit.** After the task starts, show "installing in the background" and
   exit the app. The download/install task belongs to the system service and
   survives our exit (same behavior as Remote Package Installer). The user
   relaunches the updated app from the home menu.

**First console spike:** before building the whole M1 UI, verify on the console
that BGFT accepts a URL task for a fake-signed PKG while that same title is
running. If it refuses, fall back to exit-first messaging (install after
closing) - the plan keeps the install strategy behind one small interface so
this only changes one file.

Startup check: on launch, if `skipUpdateCheck` is false, silently check and show
a footer badge if an update exists (no modal until the user asks).

### Why BGFT-with-URL over in-app download

- No 2x disk usage, no hash-verification code, no partial-file cleanup.
- It is the proven path (Remote Package Installer, PS4PackageLink).
- Downside: less in-app progress; mitigated by the system notification and a
  clear status message.

In-app download + install-from-path stays as a fallback if BGFT URL proves
unreliable on the target firmware.

## Versioning and release pipeline

- `APP_VERSION` in `core/version.h`; tag releases `vX.Y.Z`.
- GitHub Actions workflow: build PKG on tag, attach `PKGStore-vX.Y.Z.pkg` to
  the release. That asset is exactly what the updater fetches.
- PKG version field (in the GP4/param) must increase too, so the PS4 installer
  treats it as an update of the same title.

## TorBox provider (M2 outline, not designed in detail yet)

Mirrors DPI's `FileHostBase`: `resolve(url, apiKey) -> direct URL`.
TorBox API: create a web download for a direct link, poll until ready, request
the download URL. WebDAV is the fallback. The downloads screen then shows
queue items with progress, sourced from this provider.

## Milestones

- **M1 (this build):** shell + updater. Downloads screen (empty state), options
  menu, config, GitHub check, BGFT install, CI release pipeline, host tests.
- **M2:** link input + TorBox provider + download queue with progress/resume.
- **M3:** catalog/store browsing, settings page, polish.

## Testing

- Host unit tests (`make test`): semver compare, release JSON parsing (fixture
  files), config round-trip, asset selection.
- Build verification here: OpenOrbis toolchain compiles and links the PKG.
- On-console (human partner): install PKG, open app, run "Check for updates"
  against a deliberately older build, confirm install/relaunch.

## Toolchain setup (first implementation steps)

1. Install OpenOrbis PS4 Toolchain on this Linux machine (prebuilt release if
   available for Linux; otherwise build from source; Pacbrew via pacman as
   last resort).
2. Install a PKG packaging path: .NET SDK + LibOrbisPkg (PkgEditor CLI) or the
   tooling shipped with the toolchain/templates.
3. Prove it end-to-end with a hello-world SDL2+ImGui PKG before growing the app.

## Decisions

- Platform/stack (B): human partner approved in conversation.
- Updater = BGFT URL task, startup silent check: my call, rationale above.
- App name/title ID defaults: my call, trivially changeable.
- TorBox is M2: follows from "just the updater for now".
- PKG type: normal fake-signed homebrew PKG (installed via GoldHEN). Debug BGFT
  entry point is runtime-optional, never required.
- TLS: vendor a CA bundle (Mozilla roots) and verify strictly through
  libSceSsl; a `insecureTls` config flag exists as an escape hatch only.
- No prior prototype is installed: this is a fresh title. Content ID is set
  once and never changed, so every later release installs *over* the app.
- GitHub repo must be public for the unauthenticated API check and for BGFT
  (which cannot send auth headers to the asset URL).

## Open items for the builder

- Nothing blocking: repo (`notoriousnick04/pacman`), name (Pacman), and target
  (FW 12.00 + GoldHEN) are all decided. Title ID and content ID are the
  builder's defaults and never change afterwards.
