# Pacman

A private-use PKG store and downloader for jailbroken PS4 consoles, running as
homebrew on the console itself: a downloads screen, an options menu, and a
QR-code web setup page for pasting TorBox keys and PKG links from your phone.

```
+------------------------------------------------------+
| PACMAN  v0.0.1                                       |
+------------------------------------------------------+
|                                                      |
|   No downloads yet.                                  |
|   OPEN WEB SETUP TO PASTE LINKS                       |
|                                                      |
+------------------------------------------------------+
| Cross: select    Circle: back    Options: menu        |
+------------------------------------------------------+
```

## Prerequisites

- A jailbroken PS4 with **GoldHEN** (developed against firmware 12.00).
- For building: Linux or macOS with `clang`, `lld`, `make`, and the
  [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)
  v0.5.4 (or newer).
- .NET 8 SDK - only needed to build the PKG packaging tool on first use.

## Building

```bash
# toolchain: extract toolchain-llvm-18.tar.gz from the OpenOrbis releases to
# ~/opt/orbis (or set OO_PS4_TOOLCHAIN to wherever OpenOrbis/PS4Toolchain lives)

make test    # host unit tests (no PS4 needed)
make ps4     # build/pacman.elf
make pkg     # build/pacman.pkg (bootstraps PkgTool into tools/.cache on first run)
```

`make pkg` produces an installable fake-signed PKG.

## Installing

1. Copy `build/pacman.pkg` to the console (USB or FTP).
2. Install it with GoldHEN's package installer.
3. Launch **Pacman** from the home menu.

## Web setup and downloads

Options -> WEB SETUP shows a QR code. Scanning it opens a small page served by
the console itself (`http://<ps4-ip>:8080/<token>/`, tokenized so other devices
on the LAN cannot push downloads):

- **TorBox API key** - saved to the config; the page only shows whether a key is set.
- **Links** - one per line. They are queued immediately and downloaded by the
  console, one at a time, with progress on the TV and on the page.

`.pkg` downloads land in `/data/pkg/` (install-ready), everything else in
`/data/pacman/downloads/`. A link is downloaded directly when it ends in
`.pkg` or no TorBox key is set; otherwise it goes through TorBox
(`createwebdownload` -> wait until ready -> `requestdl`). Torrents/magnets are
not supported yet. Transfers write `<name>.part` and are renamed on success;
quitting cancels the transfer and removes the partial file.

The web server only runs while the app is open.

## Layout

| path | purpose |
|------|---------|
| `src/core/` | platform-free logic (config, queue, TorBox shapes, web form and page) |
| `src/ui/` | ImGui screens, input mapping, flow transitions, software rasterizer |
| `src/platform/ps4/` | libSceHttp/Ssl and BGFT implementations |
| `src/platform/host/` | host stubs so core logic can be unit-tested |
| `tests/` | host unit tests (`make test`) |
| `pkg/` | packaged system files (`sce_sys`, `sce_module`) |
| `assets/` | runtime assets (font, CA bundle) |
| `tools/` | icon generator, PKG builder bootstrap |

## Credits

- [LibOrbisPkg](https://github.com/OpenOrbis/LibOrbisPkg) - PKG packaging
- [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) - SDK and stubs
- [Dear ImGui](https://github.com/ocornut/imgui), [SDL2](https://www.libsdl.org/), [cJSON](https://github.com/DaveGamble/cJSON)
- [DirectPackageInstaller](https://github.com/marcussacana/DirectPackageInstaller) - the BGFT install reference

## Disclaimer

For legitimate personal use with your own backups. Piracy is not supported.
You are responsible for how you use this software.
