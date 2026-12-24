import tempfile
import unittest
from pathlib import Path

from tools.nxs_fwsc_survey import entropy, survey


class FwscSurveyTests(unittest.TestCase):
    def test_entropy_constant(self):
        self.assertEqual(entropy(bytes(1024)), 0.0)

    def test_entropy_two_symbols(self):
        self.assertEqual(entropy(b"\x00\xff" * 512), 1.0)

    def test_survey_preserves_original_and_blocks_install(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fmini.fwsc"
            original = bytes(range(256)) * 3
            path.write_bytes(original)
            result = survey(path, block_size=256)
            self.assertEqual(len(result["regions"]), 3)
            self.assertEqual(result["regions"][0]["start"], 0)
            self.assertEqual(result["regions"][-1]["end_exclusive"], 768)
            self.assertFalse(result["container_format_verified"])
            self.assertFalse(result["install_allowed"])
            self.assertEqual(path.read_bytes(), original)

    def test_invalid_block_size_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fmini.fwsc"
            path.write_bytes(b"hello")
            with self.assertRaises(ValueError):
                survey(path, block_size=0)

    def test_empty_file_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "empty.fwsc"
            path.touch()
            with self.assertRaises(ValueError):
                survey(path)


if __name__ == "__main__":
    unittest.main()
