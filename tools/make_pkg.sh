#!/usr/bin/env bash
# Builds a fake PKG from a GP4 project using LibOrbisPkg's PkgTool.Core.
# Bootstraps the tool into tools/.cache on first run (needs .NET 8 SDK).
# Usage: tools/make_pkg.sh <project.gp4> <output_dir>
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LIBORBIS_COMMIT="92a4e7f8e5914cb06b52ba3ae6b0675da438a051"
CACHE="${PACMAN_TOOLS_CACHE:-$ROOT/tools/.cache}"
LIBORBIS_DIR="$CACHE/LibOrbisPkg"
PKGTOOL="$LIBORBIS_DIR/PkgTool.Core/bin/Release/net8.0/PkgTool.Core.dll"

find_dotnet() {
  if command -v dotnet >/dev/null 2>&1; then echo dotnet
  elif [ -x "$HOME/.dotnet/dotnet" ]; then echo "$HOME/.dotnet/dotnet"
  else
    echo "error: dotnet not found - install the .NET 8 SDK" >&2
    exit 1
  fi
}
DOTNET="$(find_dotnet)"
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1

if [ ! -f "$PKGTOOL" ]; then
  mkdir -p "$CACHE"
  if [ ! -d "$LIBORBIS_DIR/.git" ]; then
    git clone -q https://github.com/OpenOrbis/LibOrbisPkg "$LIBORBIS_DIR"
  fi
  git -C "$LIBORBIS_DIR" fetch -q origin "$LIBORBIS_COMMIT" 2>/dev/null || true
  git -C "$LIBORBIS_DIR" checkout -q "$LIBORBIS_COMMIT"
  "$DOTNET" build -c Release "$LIBORBIS_DIR/PkgTool.Core/PkgTool.Core.csproj" >/dev/null
fi

GP4="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
mkdir -p "$2"
OUT="$(cd "$2" && pwd)"

cd "$(dirname "$GP4")"
"$DOTNET" "$PKGTOOL" pkg_build "$GP4" "$OUT"
