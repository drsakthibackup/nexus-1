#!/usr/bin/env python3
"""Read-only structural and CRC inspection of fm1-dock .dock modules.

A valid upstream .dock package is NOT automatically compatible with NEXUS OS.
"""
import argparse
import json
import struct
import zlib
from pathlib import Path

HEADER = struct.Struct("<III24sIIIIIIIIIII")
MAGIC = 0x52425248
ABI = 2
FIELDS = ("magic", "abi", "flags", "name", "version", "code_size",
          "data_size", "bss_size", "rt_size", "worst_cycles",
          "desc", "base", "n_relocs", "reserved", "crc")
MAX_FILE = 32 * 1024 * 1024

def inspect_dock(path):
    blob = Path(path).read_bytes()
    if not (HEADER.size <= len(blob) <= MAX_FILE):
        raise ValueError("invalid file length")
    h = dict(zip(FIELDS, HEADER.unpack_from(blob)))
    if h["magic"] != MAGIC:
        raise ValueError("invalid .dock magic")
    if h["abi"] != ABI:
        raise ValueError("unsupported upstream ABI")
    n_ram = (h["reserved"] & 0xFFFF) if h["flags"] & 0x10000 else 0
    n = h["n_relocs"] + n_ram
    if n > (len(blob) - HEADER.size) // 4:
        raise ValueError("truncated relocation table")
    offset = (HEADER.size + 4 * n + 255) & ~255
    image_len = h["code_size"] + h["data_size"] + h["rt_size"]
    if offset > len(blob) or image_len > len(blob) - offset:
        raise ValueError("truncated image")
    reloc = blob[HEADER.size:HEADER.size + 4 * n]
    image = blob[offset:offset + image_len]
    crc = zlib.crc32(blob[:76] + reloc + image) & 0xFFFFFFFF
    if crc != h["crc"]:
        raise ValueError("CRC mismatch")
    return {"name": h["name"].split(b"\0", 1)[0].decode("ascii", "replace"),
            "upstream_abi": h["abi"], "code_bytes": h["code_size"],
            "data_bytes": h["data_size"], "bss_bytes": h["bss_size"],
            "ram_text_bytes": h["rt_size"], "relocation_count": n,
            "crc_valid": True, "nexus_abi_verified": False,
            "install_allowed": False, "swap_allowed": False,
            "state": "ANALYZED_UNKNOWN"}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("package")
    a = p.parse_args()
    try:
        print(json.dumps(inspect_dock(a.package), sort_keys=True))
    except (OSError, ValueError) as exc:
        print(json.dumps({"error": str(exc), "install_allowed": False,
                          "swap_allowed": False, "state": "ANALYZED_UNSUPPORTED"}))
        raise SystemExit(1)

if __name__ == "__main__":
    main()
