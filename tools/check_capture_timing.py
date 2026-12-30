#!/usr/bin/env python3
"""Audit host sampling intervals and observed counter/pad values offline."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path
from statistics import median
import sys


ROOT = Path(__file__).resolve().parents[1] / "analysis"
DEFAULTS = [ROOT / name for name in ("manual-ab1g39yx", "manual-kbd7cnao", "manual-w7tvoj7n")]
FIELDS = ("ms", "counter", "counter_end", "pad")


def samples(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        header = reader.fieldnames or []
        if len(set(header)) != len(header) or not set(FIELDS).issubset(header):
            raise ValueError(f"expected unique columns including {FIELDS}")
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"line {reader.line_num}: wrong column count")
            for key in FIELDS:
                if not row[key].isascii() or not row[key].isdecimal():
                    raise ValueError(f"line {reader.line_num}: invalid {key}")
            ms, counter, end, pad = (int(row[key]) for key in FIELDS)
            if counter != end or counter > 0xFFFFFFFF:
                raise ValueError(f"line {reader.line_num}: unequal or invalid uint32 counters")
            if pad > 0xFFFF:
                raise ValueError(f"line {reader.line_num}: invalid uint16 pad")
            yield reader.line_num, ms, counter, pad


def audit(path):
    intervals = []
    steps = Counter()
    changes = Counter()
    masks = Counter()
    first = previous = None
    for line, ms, counter, pad in samples(path):
        if previous is None:
            first = (ms, counter)
        else:
            last_ms, last_counter, last_pad = previous
            if ms <= last_ms or counter < last_counter:
                raise ValueError(f"line {line}: non-increasing ms or decreasing counter")
            step = counter - last_counter
            intervals.append(ms - last_ms)
            steps[step] += 1
            if pad != last_pad:
                changes[step] += 1
        masks[pad] += 1
        previous = (ms, counter, pad)
    if not intervals:
        raise ValueError("need at least two samples")

    intervals.sort()
    count = len(intervals)
    return {
        "capture": str(path),
        "samples": count + 1,
        "host_ms": [first[0], previous[0]],
        "interval_ms": {"min": intervals[0], "median": median(intervals),
                        "p95": intervals[(95 * count - 1) // 100], "max": intervals[-1]},
        "counter": [first[1], previous[1]],
        "intervals_by_counter_delta": dict(sorted(steps.items())),
        "gap_intervals": count - steps[0] - steps[1],
        "unobserved_integer_values_in_span": previous[1] - first[1] - count + steps[0],
        "distinct_masks": len(masks),
        "nonzero_samples": count + 1 - masks[0],
        "pad_changes": sum(changes.values()),
        "pad_changes_by_counter_delta": dict(sorted(changes.items())),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="*", type=Path, default=DEFAULTS,
                         help="capture directories or scene.csv files (default: all three Phase 6 logs)")
    failed = False
    for capture in parser.parse_args().captures:
        path = capture / "scene.csv" if capture.is_dir() else capture
        try:
            print(json.dumps(audit(path), indent=2))
        except (OSError, ValueError, csv.Error) as exc:
            print(f"{path}: {exc}", file=sys.stderr)
            failed = True
    print("Counter gaps count absent integers only. Pad changes compare adjacent rows; "
          "CSV order cannot establish read order, event times or frame mapping.",
          file=sys.stderr)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
