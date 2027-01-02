#!/usr/bin/env python3
"""Bounded offline cross-check of descriptor snapshots against scene samples.

Each descriptor snapshot must be backed by a scene.csv row with the same
(manager, counter) pair, respecting repeated rows/snapshots as a multiset. The
check does not require every scene row to have a descriptor snapshot: captures
may be incomplete by design. No runtime or project data is changed.

Usage: python tools/check_descriptor_alignment.py path/to/capture-directory
"""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import sys

import check_descriptor_heads as descriptor_heads
import check_manual_capture as manual_capture
from check_record_remaps import MAX_CSV_BYTES


class AlignmentError(ValueError):
    """Descriptor snapshots do not align with the bounded scene capture."""


def _read_descriptor_counts(path):
    """Validate JSONL snapshots and count their (manager, counter) keys."""
    if not path.exists():
        raise AlignmentError(f"descriptor data is missing: {path}")
    counts = Counter()
    snapshots = groups = 0
    try:
        for item in descriptor_heads.iter_snapshots(path):
            counts[(int(item["manager"], 16), item["counter"])] += 1
            snapshots += 1
            groups += len(item["groups"])
    except descriptor_heads.AuditError as exc:
        raise AlignmentError(f"{path}: {exc}") from exc

    if snapshots == 0:
        raise AlignmentError(f"{path}: no descriptor snapshots")
    if groups == 0:
        raise AlignmentError(f"{path}: no descriptor group data")
    return counts, snapshots, groups


def cross_check(capture_dir):
    """Validate and return alignment counts for a capture directory."""
    capture_dir = Path(capture_dir)
    scene_path = capture_dir / "scene.csv"
    descriptor_path = capture_dir / "descriptor_heads.jsonl"

    try:
        if scene_path.stat().st_size > MAX_CSV_BYTES:
            raise AlignmentError(f"{scene_path}: file exceeds {MAX_CSV_BYTES} byte limit")
        scene_rows = manual_capture.read_scene(scene_path)
    except (OSError, csv.Error, UnicodeError, manual_capture.CaptureError) as exc:
        raise AlignmentError(f"cannot read {scene_path}: {exc}") from exc

    descriptor_counts, snapshots, groups = _read_descriptor_counts(descriptor_path)
    scene_counts = Counter((row["manager"], row["counter"]) for row in scene_rows)

    unmatched = sum(count for key, count in descriptor_counts.items()
                    if key not in scene_counts)
    excess = sum(max(0, count - scene_counts[key])
                 for key, count in descriptor_counts.items() if key in scene_counts)
    if unmatched or excess:
        unmatched_examples = [
            f"manager=0x{manager:08X},counter={counter},snapshots={count}"
            for (manager, counter), count in descriptor_counts.items()
            if (manager, counter) not in scene_counts
        ][:5]
        excess_examples = [
            f"manager=0x{manager:08X},counter={counter},snapshots={count},scene_rows={scene_counts[(manager, counter)]}"
            for (manager, counter), count in descriptor_counts.items()
            if 0 < scene_counts[(manager, counter)] < count
        ][:5]
        details = []
        if unmatched:
            details.append(f"{unmatched} unmatched snapshot(s): " + "; ".join(unmatched_examples))
        if excess:
            details.append(f"{excess} excess duplicate snapshot(s): " + "; ".join(excess_examples))
        raise AlignmentError("; ".join(details))

    matched = snapshots - unmatched - excess
    return {
        "status": "aligned",
        "scene_rows": len(scene_rows),
        "scene_manager_counter_keys": len(scene_counts),
        "descriptor_manager_counter_keys": len(descriptor_counts),
        "descriptor_snapshots": snapshots,
        "descriptor_groups": groups,
        "matched_snapshots": matched,
        "unmatched_snapshots": unmatched,
        "excess_snapshots": excess,
        # This is expected to be nonzero for partial captures; no completeness
        # assumption is made about descriptor sampling.
        "scene_rows_without_descriptor": len(scene_rows) - matched,
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_dir", type=Path,
                        help="directory containing scene.csv and descriptor_heads.jsonl")
    args = parser.parse_args(argv)
    try:
        report = cross_check(args.capture_dir)
    except (AlignmentError, OSError) as exc:
        print(f"descriptor alignment failed: {exc}", file=sys.stderr)
        return 2
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
