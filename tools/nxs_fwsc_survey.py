#!/usr/bin/env python3
"""Read-only byte-region survey for original FM1 update packages.

Descriptive measurements only: no decompression, execution, or conversion.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path

MAX_SIZE = 32 * 1024 * 1024


def entropy(data):
    if not data:
        return 0.0
    counts = [0] * 256
    for byte in data:
        counts[byte] += 1
    n = len(data)
    return round(-sum((c / n) * math.log2(c / n) for c in counts if c), 4)


def survey(path, block_size=16384):
    path = Path(path)
    if not path.is_file():
        raise ValueError("not a regular file")
    if not isinstance(block_size, int) or not 256 <= block_size <= 1048576:
        raise ValueError("block_size outside allowed range")
    data = path.read_bytes()
    if not 0 < len(data) <= MAX_SIZE:
        raise ValueError("empty or oversized package")
    regions = []
    for start in range(0, len(data), block_size):
        block = data[start:start + block_size]
        regions.append({
            "start": start, "end_exclusive": start + len(block),
            "entropy_bits_per_byte": entropy(block),
            "zero_bytes": block.count(0),
            "ff_bytes": block.count(255),
        })
    return {
        "filename": path.name, "size_bytes": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "block_size": block_size, "regions": regions,
        "interpretation": "DESCRIPTIVE_ONLY",
        "container_format_verified": False,
        "engine_extracted": False,
        "ui_extracted": False,
        "conversion_supported": False,
        "install_allowed": False,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package")
    parser.add_argument("--block-size", type=int, default=16384)
    args = parser.parse_args()
    try:
        print(json.dumps(survey(args.package, args.block_size), indent=2))
    except (OSError, ValueError) as exc:
        print(json.dumps({"error": str(exc), "install_allowed": False}))
        raise SystemExit(1)


if __name__ == "__main__":
    main()
