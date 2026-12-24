"""Additional read-only NXS Dock parser regression tests.

These fixtures are synthetic. Passing them never authorizes FM1 installation.
"""
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from tools.nxs_dock_inspect import HEADER, MAGIC, inspect_dock


def package(*, abi=2, flags=0, code=b"\x01\x02\x03\x04", reloc=(),
            n_relocs=None, reserved=0):
    if n_relocs is None:
        n_relocs = len(reloc)
    fields = [MAGIC, abi, flags, b"TEST", 1, len(code), 0, 0, 0,
              0, 0, 0x02200000, n_relocs, reserved, 0]
    head = HEADER.pack(*fields)
    table = b"".join(struct.pack("<I", x) for x in reloc)
    crc = zlib.crc32(head[:76] + table + code) & 0xffffffff
    prefix = head[:76] + struct.pack("<I", crc) + table
    padded = prefix + b"\xff" * ((-len(prefix)) % 256)
    return padded + code


class DockBoundaryTests(unittest.TestCase):
    def inspect_bytes(self, payload):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixture.dock"
            path.write_bytes(payload)
            return inspect_dock(path)

    def test_empty_rejected(self):
        with self.assertRaises(ValueError):
            self.inspect_bytes(b"")

    def test_short_header_rejected(self):
        with self.assertRaises(ValueError):
            self.inspect_bytes(package()[:79])

    def test_wrong_abi_rejected(self):
        with self.assertRaisesRegex(ValueError, "ABI"):
            self.inspect_bytes(package(abi=3))

    def test_truncated_image_rejected(self):
        with self.assertRaises(ValueError):
            self.inspect_bytes(package()[:-1])

    def test_relocation_count_overflow_rejected(self):
        with self.assertRaises(ValueError):
            self.inspect_bytes(package(n_relocs=0xffffffff))

    def test_crc_tampering_rejected(self):
        payload = bytearray(package())
        payload[-1] ^= 0xff
        with self.assertRaisesRegex(ValueError, "CRC"):
            self.inspect_bytes(payload)

    def test_valid_relocation_table_still_not_installable(self):
        result = self.inspect_bytes(package(reloc=(0,)))
        self.assertEqual(result["relocation_count"], 1)
        self.assertTrue(result["crc_valid"])
        self.assertFalse(result["nexus_abi_verified"])
        self.assertFalse(result["install_allowed"])
        self.assertFalse(result["swap_allowed"])


if __name__ == "__main__":
    unittest.main()
