#!/usr/bin/env bash
# Publish existing, CI-tested preview artifacts once, then use the verified release
# archives for all future installer deployments. No changes to the OTA manifest.
set -euo pipefail
REPO="${GITHUB_REPOSITORY:-drsakthibackup/nexus-1}"
TAG=nexus-os-fm1-preview-2
COMMIT=c6173f14bc95f0df2aa32b1924ca264ce35f43b0
FM_SHA=c7100f2a0653d837a69c220027c7ce63e68ea67a27b34926b00522382f586015
ESP_SHA=8add8f268632f2af394183510e55689f1a7da7e15b31f286dfb3471cccf56c28
OUT="${1:-preview-site}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
verify_archives() {
  (cd "$TMP"; printf '%s  %s\n' "$FM_SHA" fm1-preview2-artifact.zip "$ESP_SHA" nexus1-preview521-artifact.zip | sha256sum -c -)
}
if [[ -n "${NEXUS_LOCAL_ARTIFACT_DIR:-}" ]]; then
  cp "$NEXUS_LOCAL_ARTIFACT_DIR/fm1-preview2-artifact.zip" "$TMP/"
  cp "$NEXUS_LOCAL_ARTIFACT_DIR/nexus1-preview521-artifact.zip" "$TMP/"
elif gh release view "$TAG" --repo "$REPO" >/dev/null 2>&1; then
  gh release download "$TAG" --repo "$REPO" --dir "$TMP" --pattern 'fm1-preview2-artifact.zip' --pattern 'nexus1-preview521-artifact.zip'
else
  gh api "repos/$REPO/actions/artifacts/17378975499/zip" > "$TMP/fm1-preview2-artifact.zip"
  gh api "repos/$REPO/actions/artifacts/17379116252/zip" > "$TMP/nexus1-preview521-artifact.zip"
  verify_archives
  for f in nexus-os-fm1-preview.fwsc nexus-os-fm1-source.tar.gz BUILD-INFO.txt SHA256SUMS; do
    unzip -p "$TMP/fm1-preview2-artifact.zip" "$f" > "$TMP/$f"
  done
  gh release create "$TAG" --repo "$REPO" --target "$COMMIT" --prerelease \
    --title 'NEXUS OS FM1 Preview #2 + NEXUS-1 Build #521' \
    --notes 'Development preview, not hardware validated. FM1 only (not SMK-37); companion only for ES3C28P. SINE and KEYS test local/remote switching, not instant loading of existing .fwsc packages. Back up and confirm compatible flash before writing. The corresponding GPL-3.0-only modified firmware source, original notices, build recipe and checksums are in the FM1 archive. This is not the NEXUS-1 OTA update channel.' \
    "$TMP/fm1-preview2-artifact.zip" "$TMP/nexus1-preview521-artifact.zip" \
    "$TMP/nexus-os-fm1-preview.fwsc" "$TMP/nexus-os-fm1-source.tar.gz" "$TMP/BUILD-INFO.txt" "$TMP/SHA256SUMS"
fi
verify_archives
mkdir -p "$OUT/firmware"
for f in nexus-os-fm1-preview.fwsc fm1-splash.png; do
  unzip -p "$TMP/fm1-preview2-artifact.zip" "$f" > "$OUT/firmware/$f"
done
unzip -p "$TMP/nexus1-preview521-artifact.zip" nexus1-es3c28p-hardware-test.zip > "$TMP/esp-inner.zip"
unzip -p "$TMP/esp-inner.zip" nexus1-es3c28p-merged.bin > "$OUT/firmware/nexus1-es3c28p-preview521-merged.bin"
(cd "$OUT/firmware"; sha256sum -c <<'HASHES'
bdbcd07db557fd773b74c85c354b1bf7ab653c0d67735fc07e453cd62b80dc26  nexus-os-fm1-preview.fwsc
2d4ffb8c7e5f4c6e086725a32169ea41737ecb746dcd5e339972258db11f8e87  nexus1-es3c28p-preview521-merged.bin
HASHES
)
cat > "$OUT/manifest-es3c28p-preview521.json" <<'JSON'
{
  "$schema": "https://esphome.github.io/esp-web-tools/manifest.schema.json",
  "name": "NEXUS-1 ES3C28P Resident Preview",
  "version": "0.3.5-build521",
  "new_install_prompt_erase": true,
  "builds": [
    {"chipFamily":"ESP32-S3","parts":[{"path":"firmware/nexus1-es3c28p-preview521-merged.bin","offset":0}]}
  ]
}
JSON
