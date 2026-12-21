#!/usr/bin/env bash
# Preserve the exact build confirmed by the owner, not a later recompilation.
set -euo pipefail
REPO="${GITHUB_REPOSITORY:-drsakthibackup/nexus-1}"
TAG=nexus1-build526-recovery
COMMIT=c7fa289ba460c5e9363a6d4801f0ceb2f9e1b1db
ARTIFACT=17402056721
SHA=2d7d7a8abd04797978c2fd5eb422e27fc039ee6768175f2cea3d83cee8bcd7ff
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
if gh release view "$TAG" --repo "$REPO" >/dev/null 2>&1; then
  gh release download "$TAG" --repo "$REPO" --dir "$TMP" --pattern build526-artifact.zip
else
  gh api "repos/$REPO/actions/artifacts/$ARTIFACT/zip" > "$TMP/build526-artifact.zip"
fi
(cd "$TMP"; printf '%s  %s\n' "$SHA" build526-artifact.zip | sha256sum -c -)
unzip -p "$TMP/build526-artifact.zip" nexus1-es3c28p-hardware-test.zip > "$TMP/build526-flash-package.zip"
unzip -p "$TMP/build526-flash-package.zip" nexus1-es3c28p-merged.bin > "$TMP/nexus1-build526-merged.bin"
unzip -p "$TMP/build526-flash-package.zip" nexus1-es3c28p-ota.bin > "$TMP/nexus1-build526-ota.bin"
unzip -p "$TMP/build526-flash-package.zip" OTA-MANIFEST.json > "$TMP/OTA-MANIFEST.json"
python - "$TMP" <<'PY'
from pathlib import Path
import hashlib, json, sys
p=Path(sys.argv[1])
m=json.loads((p/'OTA-MANIFEST.json').read_text())
data=(p/'nexus1-build526-ota.bin').read_bytes()
assert m['board']=='es3c28p' and m['build']==526
assert m['size']==len(data) and m['sha256']==hashlib.sha256(data).hexdigest()
assert (p/'nexus1-build526-merged.bin').stat().st_size>len(data)
PY
(test -s "$TMP/build526-flash-package.zip")
if ! gh release view "$TAG" --repo "$REPO" >/dev/null 2>&1; then
  (cd "$TMP"; sha256sum *.bin build526-flash-package.zip build526-artifact.zip > SHA256SUMS)
  gh release create "$TAG" --repo "$REPO" --target "$COMMIT" --prerelease \
    --title 'NEXUS-1 Build 526 — two-way switching recovery baseline' \
    --notes 'Exact successful Actions build with owner-confirmed USB resident discovery and two-way SINE/KEYS selection. ES3C28P only. This is a recovery archive, not an OTA-channel downgrade. Use a compatible USB flasher if a recovery install is required. Existing FM1 preview #2 remains separate.' \
    "$TMP/build526-artifact.zip" "$TMP/build526-flash-package.zip" "$TMP/nexus1-build526-merged.bin" "$TMP/nexus1-build526-ota.bin" "$TMP/OTA-MANIFEST.json" "$TMP/SHA256SUMS"
fi
