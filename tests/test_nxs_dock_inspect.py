import struct
import tempfile
import unittest
import zlib
from pathlib import Path
from tools.nxs_dock_inspect import HEADER, MAGIC, inspect_dock

def sample():
    image = b"\\x01\\x02\\x03\\x04"
    fields = [MAGIC, 2, 0, b"TEST", 1, 0x02200000, 4, 0, 0, 0, 0, 0, 0, 0, 0]
    header = HEADER.pack(*fields)
    crc = zlib.crc32(header[:76] + image) & 0xFFFFFFFF
    return header[:76] + struct.pack("<I", crc) + b"\\xff" * 176 + image

class DockInspectTests(unittest.TestCase):
    def test_valid_structure_still_blocks_install(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "test.dock"
            p.write_bytes(sample())
            result = inspect_dock(p)
            self.assertTrue(result["crc_valid"])
            self.assertFalse(result["install_allowed"])
            self.assertFalse(result["swap_allowed"])
    def test_corrupt_crc_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "test.dock"
            p.write_bytes(sample()[:-1] + b"\\x00")
            with self.assertRaises(ValueError):
                inspect_dock(p)
if __name__ == "__main__":
    unittest.main()
