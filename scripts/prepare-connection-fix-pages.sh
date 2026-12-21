#!/usr/bin/env bash
# Website-only repair of the verified Build 522 deployment; preserve every
# firmware image and OTA manifest. Abort if the live OTA has since changed.
set -euo pipefail
REPO="${GITHUB_REPOSITORY:-drsakthibackup/nexus-1}"
OUT="${1:-publish-site}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
[[ ! -e "$OUT" ]] || { echo "Output already exists: $OUT"; exit 1; }
if [[ -n "${NEXUS_LOCAL_PAGES_ZIP:-}" ]]; then
  cp "$NEXUS_LOCAL_PAGES_ZIP" "$TMP/pages.zip"
else
  gh api "repos/$REPO/actions/artifacts/17398874936/zip" > "$TMP/pages.zip"
fi
(cd "$TMP"; echo 'da79a1977de12783b28f4208973b48cd1321a44cb3f0677ed2a473c0198ed7bc  pages.zip' | sha256sum -c -)
mkdir -p "$OUT"
unzip -p "$TMP/pages.zip" artifact.tar | tar -xf - --no-same-owner -C "$OUT"
if [[ -z "${NEXUS_LOCAL_PAGES_ZIP:-}" ]]; then
  curl -fLsS --retry 3 "https://drsakthibackup.github.io/nexus-1/ota-es3c28p.json?v=${GITHUB_RUN_ID}" > "$TMP/live-ota.json"
  cmp "$TMP/live-ota.json" "$OUT/ota-es3c28p.json" || { echo "Live OTA changed. Refusing to replace it with Build 522."; exit 1; }
fi
# Save hashes for all device firmware/manifest assets before changing only UI files.
(cd "$OUT"; find firmware -type f -print0 | sort -z | xargs -0 sha256sum; sha256sum manifest-es3c28p.json manifest-es3c28p-preview521.json ota-es3c28p.json) > "$TMP/assets.sha256"
cp site/index.html site/installer.css site/fm1-installer.js "$OUT/"
cp -R site/vendor/. "$OUT/vendor/"
sed -i 's/__BUILD_NUMBER__/522/g' "$OUT/index.html"
(cd "$OUT"; sha256sum -c "$TMP/assets.sha256")
python - "$OUT" <<'PY'
from pathlib import Path
import hashlib,json,sys
root=Path(sys.argv[1]); m=json.loads((root/"ota-es3c28p.json").read_text())
data=(root/"firmware/nexus1-es3c28p-ota.bin").read_bytes()
assert m["build"]==522 and m["board"]=="es3c28p" and len(data)==m["size"] and hashlib.sha256(data).hexdigest()==m["sha256"]
print("Preserved OTA Build 522:",m["sha256"])
PY
NEXUS_PACKAGE_PATH="$OUT/firmware/nexus-os-fm1-preview.fwsc" node --test tests/nexus-installer.test.mjs
