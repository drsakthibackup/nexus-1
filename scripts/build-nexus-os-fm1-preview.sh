#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/_build/fm1-dock"
UPSTREAM=2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e
: "${JIELI_TOOLCHAIN:?toolchain required}" "${AC79_SDK:?SDK required}"
mkdir -p "$ROOT/_build"
rm -rf "$SRC"
git clone --no-checkout https://github.com/joakimeriksson/fm1-dock.git "$SRC"
git -C "$SRC" checkout --detach "$UPSTREAM"
test "$(git -C "$SRC" rev-parse HEAD)" = "$UPSTREAM"
python3 "$ROOT/scripts/apply_nexus_os_fm1.py" "$SRC" "$ROOT/assets/nexus-os/fm1-splash.png"
# Keep the normal resident host and package identity (no solo --name).
# SINE is resident; KEYS is a second independently selectable synth.
cd "$SRC"
./build.sh --board fm1 --modules keys --only
test -s build/fm1-dock.fwsc
test -s build/fm1-dock.bin
test -s build/fm1-dock_xip.bin
test -s build/modules/keys.dock
