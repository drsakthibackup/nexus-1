import unittest
from tools.nxs_fidelity_gate import assess, DIMENSIONS

A = "a" * 64
B = "b" * 64

def manifest(verdict="PASS", evidence=None):
    if evidence is None:
        evidence = ["hardware-test-record-001"]
    return {
        "original_sha256": A,
        "candidate_sha256": B,
        "dimensions": {
            name: {"verdict": verdict, "evidence": list(evidence)}
            for name in DIMENSIONS
        },
    }


class FidelityGateTests(unittest.TestCase):
    def test_all_claimed_pass_still_requires_independent_review(self):
        result = assess(manifest())
        self.assertTrue(result["evidence_complete"])
        self.assertEqual(result["authenticity_status"], "PENDING_INDEPENDENT_REVIEW")
        self.assertFalse(result["authentic_verified"])
        self.assertFalse(result["release_allowed"])
        self.assertFalse(result["install_allowed"])
        self.assertFalse(result["swap_allowed"])

    def test_missing_dimension_is_unknown(self):
        m = manifest()
        del m["dimensions"]["screen_layout_design"]
        result = assess(m)
        self.assertEqual(result["dimensions"]["screen_layout_design"]["verdict"], "UNKNOWN")
        self.assertFalse(result["evidence_complete"])

    def test_pass_without_evidence_is_unknown(self):
        result = assess(manifest(evidence=[]))
        self.assertEqual(result["dimensions"]["sound_engine_effects"]["verdict"], "UNKNOWN")
        self.assertFalse(result["evidence_complete"])

    def test_explicit_failure_blocks_fidelity(self):
        m = manifest()
        m["dimensions"]["presets_state"]["verdict"] = "FAIL"
        result = assess(m)
        self.assertFalse(result["evidence_complete"])
        self.assertEqual(result["authenticity_status"], "NOT_VERIFIED")

    def test_invalid_verdict_rejected(self):
        m = manifest()
        m["dimensions"]["navigation_controls"]["verdict"] = "APPROVED"
        with self.assertRaises(ValueError):
            assess(m)

    def test_bad_hash_rejected(self):
        m = manifest()
        m["original_sha256"] = "not-a-hash"
        with self.assertRaises(ValueError):
            assess(m)

    def test_bad_evidence_type_rejected(self):
        m = manifest()
        m["dimensions"]["sound_engine_effects"]["evidence"] = "trust me"
        with self.assertRaises(ValueError):
            assess(m)

    def test_non_object_rejected(self):
        with self.assertRaises(ValueError):
            assess([])


if __name__ == "__main__":
    unittest.main()
