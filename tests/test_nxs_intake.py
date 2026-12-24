import tempfile
import unittest
from pathlib import Path
from tools.nxs_intake import analyze

class IntakeTests(unittest.TestCase):
    def test_unknown_binary_is_never_executable(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "guru600.fwsc"
            p.write_bytes(b"not-a-module")
            result = analyze(p)
            self.assertEqual(result["state"], "ANALYZED_UNKNOWN")
            self.assertFalse(result["conversion_supported"])
            self.assertFalse(result["install_allowed"])
            self.assertFalse(result["swap_allowed"])
            self.assertEqual(p.read_bytes(), b"not-a-module")
    def test_empty_file_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "empty.fwsc"
            p.touch()
            with self.assertRaises(ValueError):
                analyze(p)
if __name__ == "__main__":
    unittest.main()
