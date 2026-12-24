#!/usr/bin/env python3
"""Read-only NXS v1 intake. Never marks unknown firmware executable."""
import argparse
import hashlib
import json
from pathlib import Path

MAX_BYTES = 32 * 1024 * 1024

def analyze(path):
    path = Path(path)
    if not path.is_file():
        raise ValueError("not a regular file")
    size = path.stat().st_size
    if size <= 0 or size > MAX_BYTES:
        raise ValueError("empty or oversized package")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(65536):
            digest.update(chunk)
    return {
        "schema_version": 1,
        "source_package_name": path.name,
        "source_sha256": digest.hexdigest(),
        "source_bytes": size,
        "source_extension": path.suffix.lower(),
        "state": "ANALYZED_UNKNOWN",
        "conversion_supported": False,
        "install_allowed": False,
        "swap_allowed": False,
        "reason": "No verified module ABI, relocation map, or source-level port.",
    }

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", nargs="+")
    args = parser.parse_args()
    for filename in args.package:
        try:
            print(json.dumps(analyze(filename), sort_keys=True))
        except (OSError, ValueError) as exc:
            print(json.dumps({"source_package_name": Path(filename).name,
                              "state": "ANALYZED_UNSUPPORTED",
                              "install_allowed": False, "swap_allowed": False,
                              "error": str(exc)}, sort_keys=True))

if __name__ == "__main__":
    main()
