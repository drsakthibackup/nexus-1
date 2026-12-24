#!/usr/bin/env python3
"""Read-only authenticity evidence gate for NEXUS OS synth conversions.

This checks a supplied evidence manifest, not actual synth equivalence.
It cannot itself prove audio, graphics, or runtime behavior; independent
hardware test evidence must be reviewed before issuing any release approval.
"""
import argparse
import json
from pathlib import Path

DIMENSIONS = (
    "screen_layout_design",
    "navigation_controls",
    "sound_engine_effects",
    "presets_state",
    "midi_sequencer_features",
    "loader_compatibility",
)
VERDICTS = frozenset(("PASS", "FAIL", "UNKNOWN"))


def assess(manifest):
    if not isinstance(manifest, dict):
        raise ValueError("manifest must be an object")
    required = ("original_sha256", "candidate_sha256", "dimensions")
    if any(k not in manifest for k in required):
        raise ValueError("missing required manifest fields")
    for field in ("original_sha256", "candidate_sha256"):
        value = manifest[field]
        if not isinstance(value, str) or len(value) != 64 or any(
            c not in "0123456789abcdef" for c in value
        ):
            raise ValueError(f"{field} must be lowercase SHA-256 hex")
    dimensions = manifest["dimensions"]
    if not isinstance(dimensions, dict):
        raise ValueError("dimensions must be an object")
    report = {}
    for name in DIMENSIONS:
        item = dimensions.get(name, {})
        if not isinstance(item, dict):
            raise ValueError(f"{name} must be an object")
        verdict = item.get("verdict", "UNKNOWN")
        if verdict not in VERDICTS:
            raise ValueError(f"invalid verdict for {name}")
        evidence = item.get("evidence", [])
        if not isinstance(evidence, list) or any(
            not isinstance(x, str) or not x.strip() for x in evidence
        ):
            raise ValueError(f"invalid evidence for {name}")
        # A PASS without a reference to actual evidence is not a PASS.
        if verdict == "PASS" and not evidence:
            verdict = "UNKNOWN"
        report[name] = {"verdict": verdict, "evidence": evidence}
    all_pass = all(x["verdict"] == "PASS" for x in report.values())
    # Evidence claims alone cannot establish authenticity or approve installs.
    return {
        "original_sha256": manifest["original_sha256"],
        "candidate_sha256": manifest["candidate_sha256"],
        "dimensions": report,
        "evidence_complete": all_pass,
        "authenticity_status": "PENDING_INDEPENDENT_REVIEW" if all_pass else "NOT_VERIFIED",
        "authentic_verified": False,
        "install_allowed": False,
        "swap_allowed": False,
        "release_allowed": False,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    args = parser.parse_args()
    try:
        result = assess(json.loads(args.manifest.read_text(encoding="utf-8")))
        print(json.dumps(result, sort_keys=True, indent=2))
    except (OSError, ValueError) as exc:
        print(json.dumps({"error": str(exc), "authentic_verified": False,
                          "release_allowed": False}))
        raise SystemExit(1)


if __name__ == "__main__":
    main()
