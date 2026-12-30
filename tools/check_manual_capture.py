#!/usr/bin/env python3
"""Validate and summarize an offline capture made by pcsx2_manual.py."""

import argparse
import csv
from collections import Counter
import json
from pathlib import Path
import re
import struct
import sys


REQUIRED_COLUMNS = (
    "ms", "counter", "context", "first_child", "registered", "manager",
    "selector", "bank0", "bank1", "exit", "counter_end", "pad", "event",
    "held", "walk", "pool_ok", "word_4f7ee0",
)
CONTEXT = 0x505430
BRANCHES = ("candidate_entries", "node_visits", "face_entries", "face_accepts", "clip_failures")
PAD_MAX = 0xFFFF
WORD_ADDRESS = 0x4F7EE0
EE_IMAGE_BASE = 0x100000


class CaptureError(ValueError):
    """A capture is malformed or does not meet the expected invariants."""


def fail(message):
    raise CaptureError(message)


def parse_int(row, key, line, *, base=10):
    value = row.get(key)
    if value is None or value == "":
        fail(f"scene.csv:{line}: missing {key}")
    try:
        return int(value, base)
    except (TypeError, ValueError):
        fail(f"scene.csv:{line}: invalid integer for {key}: {value!r}")


def read_scene(path):
    rows = []
    try:
        stream = path.open(newline="", encoding="utf-8-sig")
    except OSError as exc:
        fail(f"cannot read {path}: {exc}")
    with stream:
        reader = csv.DictReader(stream)
        header = reader.fieldnames
        if not header:
            fail(f"{path}: missing CSV header")
        duplicates = sorted({name for name in header if header.count(name) > 1})
        if duplicates:
            fail(f"{path}: duplicate columns: {', '.join(duplicates)}")
        missing = [name for name in REQUIRED_COLUMNS if name not in header]
        if missing:
            fail(f"{path}: missing required columns: {', '.join(missing)}")
        branches = tuple(k for k in BRANCHES if k in header)
        if branches and branches != BRANCHES:
            fail(f"{path}: incomplete traversal counter set")
        for line, row in enumerate(reader, start=2):
            if len(rows) >= 12000:
                fail(f"{path}: sample budget exceeded")
            if None in row:
                fail(f"{path}:{line}: extra CSV fields")
            if any(row.get(name) is None for name in REQUIRED_COLUMNS):
                fail(f"{path}:{line}: incomplete CSV row")
            parsed = {name: parse_int(row, name, line) for name in REQUIRED_COLUMNS + branches
                      if name not in ("event", "held")}
            if parsed["ms"] < 0:
                fail(f"{path}:{line}: ms must be nonnegative")
            if not 0 <= parsed["counter"] <= 0xFFFFFFFF:
                fail(f"{path}:{line}: counter is outside uint32 range")
            if parsed["context"] != CONTEXT:
                fail(f"{path}:{line}: unexpected context 0x{parsed['context']:X}")
            if parsed["counter"] != parsed["counter_end"]:
                fail(f"{path}:{line}: counter changed during sample")
            if not 0 <= parsed["pad"] <= PAD_MAX:
                fail(f"{path}:{line}: pad value outside uint16 range: {parsed['pad']}")
            if parsed["walk"] not in (0, 1) or parsed["pool_ok"] not in (0, 1):
                fail(f"{path}:{line}: walk and pool_ok must be 0 or 1")
            if parsed["pool_ok"] and not parsed["walk"]:
                fail(f"{path}:{line}: pool_ok implies walk")
            if parsed["walk"] and parsed["manager"] == 0:
                fail(f"{path}:{line}: successful walk has a null manager")
            for key, value in parsed.items():
                if key not in ("ms", "pad") and not 0 <= value <= 0xFFFFFFFF:
                    fail(f"{path}:{line}: {key} is outside uint32 range")
            rows.append(parsed)
    if not rows:
        fail(f"{path}: no samples")
    for index, (previous, current) in enumerate(zip(rows, rows[1:]), start=3):
        if current["ms"] <= previous["ms"]:
            fail(f"{path}:{index}: ms is not strictly increasing")
        if current["counter"] < previous["counter"]:
            fail(f"{path}:{index}: counter moved backwards")
    return rows


def stage_word(capture_dir):
    image_path = Path(__file__).resolve().parents[1] / "analysis/stage2.bin"
    offset = WORD_ADDRESS - EE_IMAGE_BASE
    try:
        image = image_path.read_bytes()
    except OSError as exc:
        fail(f"cannot read {image_path}: {exc}")
    if offset < 0 or offset + 4 > len(image):
        fail(f"{image_path}: too short for word at EE address 0x{WORD_ADDRESS:X}")
    return image_path, struct.unpack_from("<I", image, offset)[0]


def validate_records(path, successful_rows):
    matches = Counter((row["ms"], row["counter"], row["manager"])
                      for row in successful_rows)
    seen = Counter()
    try:
        stream = path.open(encoding="utf-8-sig")
    except OSError as exc:
        fail(f"cannot read {path}: {exc}")
    with stream:
        for line, raw in enumerate(stream, start=1):
            if not raw.strip():
                fail(f"{path}:{line}: blank JSONL record")
            try:
                record = json.loads(raw)
            except json.JSONDecodeError as exc:
                fail(f"{path}:{line}: invalid JSON: {exc.msg}")
            if not isinstance(record, dict):
                fail(f"{path}:{line}: expected a JSON object")
            for key in ("ms", "counter", "manager"):
                if key not in record:
                    fail(f"{path}:{line}: missing {key}")
            if type(record["ms"]) is not int or type(record["counter"]) is not int:
                fail(f"{path}:{line}: ms and counter must be integers")
            manager = record["manager"]
            if not isinstance(manager, str) or not re.fullmatch(r"[0-9A-Fa-f]{1,8}", manager):
                fail(f"{path}:{line}: manager must be a 1-8 digit hexadecimal string")
            key = (record["ms"], record["counter"], int(manager, 16))
            if not matches[key]:
                fail(f"{path}:{line}: record has no matching successful scene walk "
                     f"(ms={key[0]}, counter={key[1]}, manager=0x{key[2]:X})")
            if seen[key]:
                fail(f"{path}:{line}: duplicate record for one sample")
            seen[key] += 1
    if not seen:
        fail(f"{path}: no records")
    return sum(seen.values())


def summarize(capture_dir):
    scene_path = capture_dir / "scene.csv"
    records_path = capture_dir / "records.jsonl"
    rows = read_scene(scene_path)
    image_path, expected_word = stage_word(capture_dir)
    mismatches = [(index + 2, row["word_4f7ee0"]) for index, row in enumerate(rows)
                  if row["word_4f7ee0"] != expected_word]
    if mismatches:
        line, actual = mismatches[0]
        fail(f"{scene_path}:{line}: word_4f7ee0=0x{actual:08X}, but "
             f"{image_path.name} contains 0x{expected_word:08X} at "
             f"EE address 0x{WORD_ADDRESS:X}")

    successful = [row for row in rows if row["walk"]]
    pool_count = sum(row["pool_ok"] for row in rows)
    record_count = validate_records(records_path, successful)

    pad_counts = Counter(row["pad"] for row in rows)
    pad_edges = Counter((a["pad"], b["pad"]) for a, b in zip(rows, rows[1:])
                        if a["pad"] != b["pad"])
    pad_transition_count = sum(pad_edges.values())

    # Collapse consecutive successful samples by manager for a compact timeline.
    timeline = []
    for row in successful:
        manager = row["manager"]
        if not timeline or timeline[-1]["manager"] != manager:
            timeline.append({"manager": manager, "first_ms": row["ms"],
                             "last_ms": row["ms"], "walks": 1})
        else:
            segment = timeline[-1]
            segment["last_ms"] = row["ms"]
            segment["walks"] += 1

    print(f"Capture: {capture_dir}")
    print(f"Samples: {len(rows)}; successful walks: {len(successful)}; pool_ok: {pool_count}")
    intervals = [current["ms"] - previous["ms"]
                 for previous, current in zip(rows, rows[1:])]
    interval_summary = (f"; sample intervals {min(intervals)}..{max(intervals)} ms"
                        if intervals else "; sample intervals n/a (one sample)")
    print(f"Timing: {rows[0]['ms']}..{rows[-1]['ms']} ms; "
          f"{rows[-1]['ms'] - rows[0]['ms']} ms span{interval_summary}; "
          f"counter {rows[0]['counter']}..{rows[-1]['counter']}")
    print(f"word_4f7ee0: 0x{expected_word:08X} from {image_path.name}; "
          f"all {len(rows)} samples match")
    nonzero = len(rows) - pad_counts.get(0, 0)
    print(f"Pad: {nonzero}/{len(rows)} nonzero samples; "
          f"{pad_transition_count} transitions; values "
          + ", ".join(f"{value}=0x{value:04X}:{count}"
                       for value, count in sorted(pad_counts.items())))
    if pad_edges:
        print("Pad transitions by value (from -> to: count): " + ", ".join(
            f"0x{before:04X}->0x{after:04X}:{count}"
            for (before, after), count in sorted(pad_edges.items())))
    print(f"Records: {record_count} entries match successful scene rows by ms/counter/manager")
    if BRANCHES[0] in rows[0]:
        # Never turn a reset, wrap or manager transition into a huge delta.
        pairs = [(a, b) for a, b in zip(rows, rows[1:])
                 if a["manager"] == b["manager"] and a["manager"]
                 and all(a[k] <= b[k] for k in BRANCHES)]
        print(f"Comparable intervals: {len(pairs)}/{len(rows)-1}; sampled global increases:")
        for k in BRANCHES:
            print(f"  {k}: {sum(b[k]-a[k] for a, b in pairs)}")
    print("Manager timeline (successful walks):")
    if timeline:
        for segment in timeline:
            print(f"  0x{segment['manager']:08X}: ms {segment['first_ms']}.."
                  f"{segment['last_ms']}, {segment['walks']} walks")
    else:
        print("  none")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_dir", type=Path, help="directory containing scene.csv and records.jsonl")
    args = parser.parse_args(argv)
    capture_dir = args.capture_dir.resolve()
    if not capture_dir.is_dir():
        parser.error(f"not a directory: {capture_dir}")
    try:
        summarize(capture_dir)
    except (CaptureError, OSError) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1
    print("PASS: capture validation succeeded")
    return 0


if __name__ == "__main__":
    sys.exit(main())
