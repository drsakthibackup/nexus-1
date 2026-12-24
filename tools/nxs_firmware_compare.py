#!/usr/bin/env python3
"""Read-only identity inventory of original FM1 firmware and candidate modules.

This tool makes NO compatibility or authenticity claim. It never modifies inputs.
"""
import argparse
import hashlib
import json
from pathlib import Path

MAX_BYTES = 32 * 1024 * 1024


def fingerprint(path):
    path = Path(path)
    if not path.is_file():
        raise ValueError("not a regular file")
    size = path.stat().st_size
    if size < 1 or size > MAX_BYTES:
        raise ValueError("empty or oversized firmware")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while True:
            chunk = stream.read(65536)
            if not chunk:
                break
            digest.update(chunk)
    return {"filename": path.name, "size_bytes": size,
            "sha256": digest.hexdigest(), "extension": path.suffix.lower()}


def compare(original, candidate):
    src = fingerprint(original)
    dst = fingerprint(candidate)
    return {
        "original": src, "candidate": dst,
        "byte_identical": src["sha256"] == dst["sha256"] and src["size_bytes"] == dst["size_bytes"],
        "authenticity_status": "NOT_VERIFIED",
        "sound_engine_verified": False,
        "original_ui_verified": False,
        "controls_verified": False,
        "install_allowed": False,
        "swap_allowed": False,
        "note": "Different bytes do not prove different sound/UI; identical bytes do not prove loader compatibility.",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original")
    parser.add_argument("candidate")
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.original, args.candidate), indent=2, sort_keys=True))
    except (OSError, ValueError) as exc:
        print(json.dumps({"error": str(exc), "install_allowed": False, "swap_allowed": False}))
        raise SystemExit(1)


if __name__ == "__main__":
    main()
