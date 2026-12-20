#!/usr/bin/env bash
# Build a reproducible, unmodified upstream FM-1 resident-host baseline for NEXUS OS.
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail

readonly UPSTREAM_REPO="https://github.com/joakimeriksson/fm1-dock.git"
readonly UPSTREAM_COMMIT="2358f4f54eb515f7dc9096b0ee8c732c1b96ac8e"
readonly ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
readonly SRC_DIR="${ROOT}/_build/fm1-dock"

if [[ -z "${JIELI_TOOLCHAIN:-}" || -z "${AC79_SDK:-}" ]]; then
  echo "JIELI_TOOLCHAIN and AC79_SDK must be set by the build environment." >&2
  exit 2
fi

mkdir -p "${ROOT}/_build"
rm -rf "${SRC_DIR}"
git clone --no-checkout "${UPSTREAM_REPO}" "${SRC_DIR}"
git -C "${SRC_DIR}" checkout --detach "${UPSTREAM_COMMIT}"

actual="$(git -C "${SRC_DIR}" rev-parse HEAD)"
if [[ "${actual}" != "${UPSTREAM_COMMIT}" ]]; then
  echo "Upstream revision mismatch: expected ${UPSTREAM_COMMIT}, got ${actual}" >&2
  exit 3
fi

echo "Building unmodified fm1-dock baseline at ${actual}"
echo "Target: FM-1 only; module set: sine-only resident host; no hardware deployment."
cd "${SRC_DIR}"
./build.sh --board fm1 --modules none

test -s build/fm1-dock.fwsc
test -s build/fm1-dock.bin
test -s build/fm1-dock_xip.bin
sha256sum build/fm1-dock.fwsc build/fm1-dock.bin build/fm1-dock_xip.bin
