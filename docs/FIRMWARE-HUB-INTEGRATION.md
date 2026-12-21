# Firmware Hub — first integration milestone

## Upstream behavior verified

The current FM1 Buddy README and source identify the live firmware catalogue as:

- Endpoint: `https://mutant.cloud/catalog.json`
- Conditional refresh: HTTP ETag / `If-None-Match`; a not-modified response reuses the cached catalogue.
- Catalogue fields used by FM1 Buddy: `updated`, `stock`, and named firmware entries containing `name`, `author`, `version`, `date`, `what`, `pkg`, `file`, `product`, `sha256`, `size`, `beta`, `stock`, `hid.keyboard`, `hid.mouse`, and `kind`.
- The firmware package is hosted at the `pkg` URL. The Hub metadata includes expected package size, SHA-256 and target product identity.
- FM1 Buddy stores its catalogue and ETag on SD, indexes local `.fwsc` files separately, and verifies the downloaded package's size, SHA-256 and product before offering installation.

## NEXUS-1 code added in this milestone

`src/hub_catalog.h` and `src/hub_catalog.cpp` define a separate NEXUS catalogue model and parser. It:

- reads the upstream catalogue's documented fields;
- treats the M-VAVE stock package as a separate catalogue entry;
- accepts only HTTPS package URLs;
- requires a filename, product identity, non-zero size and 64-character hexadecimal SHA-256;
- records rejected metadata entries instead of presenting them as installable;
- limits the response to 512 KiB and the index to 256 firmware entries;
- sorts the resulting index for a stable UI.

This is metadata parsing only. It does **not** yet connect to Wi-Fi, fetch the catalogue, download packages, communicate with an FM-1, back up flash, or install firmware. Those operations remain disabled until their transport and recovery paths are implemented and tested.

## Next implementation steps

1. Add Wi-Fi provisioning and a non-blocking network task.
2. Fetch `catalog.json` over certificate-validated HTTPS; save to a temporary SD file, validate it, then atomically replace the cache.
3. Persist the ETag and last successful update timestamp. Handle HTTP 304 without replacing the cache.
4. Add the Firmware Hub page: search, device filters (FM-1 / SMK-37), stock/beta labels, package details and local/online status. The first hardware-browser slice now scans the SD-card root and `/firmware` for `.fwsc` and `.bin` packages and displays a bounded local list.
5. Add package downloads as a separate job with progress, cancellation, size/SHA-256/product verification and a temporary filename.
6. Implement FM-1 USB discovery and compatibility checks before enabling any install action.

## Licensing

FM1 Buddy is GPL-3.0-only. This first parser is a new NEXUS implementation based on the upstream catalogue's externally visible JSON schema, not a copied source file. If NEXUS later adapts GPL-covered FM1 Buddy code, preserve its notices and comply with the GPL-3.0-only distribution requirements. Third-party components and separately licensed upstream portions must be reviewed individually.
