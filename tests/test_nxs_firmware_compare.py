import tempfile
import unittest
from pathlib import Path

from tools.nxs_firmware_compare import compare, fingerprint


class FirmwareCompareTests(unittest.TestCase):
    def test_matching_bytes_do_not_authorize_install(self):
        with tempfile.TemporaryDirectory() as d:
            a = Path(d) / "original.fwsc"
            b = Path(d) / "candidate.dock"
            a.write_bytes(b"same data")
            b.write_bytes(b"same data")
            result = compare(a, b)
            self.assertTrue(result["byte_identical"])
            self.assertFalse(result["install_allowed"])
            self.assertFalse(result["swap_allowed"])
            self.assertFalse(result["original_ui_verified"])

    def test_changed_bytes_detected_without_modifying_files(self):
        with tempfile.TemporaryDirectory() as d:
            a = Path(d) / "original.fwsc"
            b = Path(d) / "candidate.dock"
            a.write_bytes(b"original")
            b.write_bytes(b"approximation")
            result = compare(a, b)
            self.assertFalse(result["byte_identical"])
            self.assertEqual(a.read_bytes(), b"original")
            self.assertEqual(b.read_bytes(), b"approximation")

    def test_empty_package_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            a = Path(d) / "empty.fwsc"
            a.touch()
            with self.assertRaises(ValueError):
                fingerprint(a)

    def test_missing_package_rejected(self):
        with self.assertRaises(ValueError):
            fingerprint("/path/that/does/not/exist.fwsc")


if __name__ == "__main__":
    unittest.main()
