#!/usr/bin/env bash
# Emits the update.json manifest consumed by the in-app updater.
# Usage: tools/gen_update_manifest.sh <tag like v0.2.0> <pkg file>
set -euo pipefail

TAG="$1"
PKG="$2"
VER="${TAG#v}"
SIZE="$(stat -c%s "$PKG")"
REPO="${GITHUB_REPOSITORY:-notoriousnick04/pacman}"

printf '{"version":"%s","pkg":{"url":"https://github.com/%s/releases/download/%s/%s","size":%s}}\n' \
  "$VER" "$REPO" "$TAG" "$(basename "$PKG")" "$SIZE"
