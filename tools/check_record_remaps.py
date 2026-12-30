#!/usr/bin/env python3
"""Audit observed record key/index remaps in the three manual capture logs.

records.jsonl contains change-triggered snapshots, not an event stream. Reported
transitions therefore bound differing observations; they do not identify when or
why a remap happened, nor establish continuous membership across capture gaps.
"""

import argparse
import csv
import json
from pathlib import Path
import re
import sys


ANALYSIS = Path(__file__).resolve().parents[1] / "analysis"
DEFAULTS = tuple(ANALYSIS / name for name in (
    "manual-ab1g39yx", "manual-kbd7cnao", "manual-w7tvoj7n"))
MAX_CSV_BYTES = 16 * 1024 * 1024
MAX_JSONL_BYTES = 64 * 1024 * 1024
MAX_ROWS = 12000
MAX_LINE_CHARS = 1024 * 1024
RECORD_STRIDE = 704
HEX = re.compile(r"[0-9A-Fa-f]{1,8}\Z")
DECIMAL = re.compile(r"[0-9]+\Z")


class AuditError(ValueError):
    """A capture is malformed or does not meet the audit invariants."""


def require(condition, message):
    if not condition:
        raise AuditError(message)


def bounded_file(path, maximum):
    try:
        size = path.stat().st_size
    except OSError as exc:
        raise AuditError(f"cannot stat {path}: {exc}") from exc
    require(size <= maximum, f"{path}: file exceeds {maximum} byte budget")


def decimal(value, path, line, field, maximum):
    require(isinstance(value, str) and DECIMAL.fullmatch(value) is not None,
            f"{path}:{line}: invalid decimal {field}")
    result = int(value, 10)
    require(0 <= result <= maximum, f"{path}:{line}: {field} is out of range")
    return result


def hex_address(value, path, line, field):
    require(isinstance(value, str) and HEX.fullmatch(value) is not None,
            f"{path}:{line}: invalid hexadecimal {field}")
    return int(value, 16)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise AuditError(f"duplicate JSON object key: {key}")
        result[key] = value
    return result


def read_scene(path):
    bounded_file(path, MAX_CSV_BYTES)
    csv.field_size_limit(MAX_LINE_CHARS)
    required = {"ms", "counter", "manager", "walk", "pool_ok"}
    samples = {}
    previous = None
    try:
        stream = path.open(newline="", encoding="utf-8-sig")
    except OSError as exc:
        raise AuditError(f"cannot read {path}: {exc}") from exc
    with stream:
        reader = csv.DictReader(stream, strict=True)
        header = reader.fieldnames or []
        require(len(header) == len(set(header)), f"{path}: duplicate CSV columns")
        require(required.issubset(header),
                f"{path}: missing CSV columns: {', '.join(sorted(required-set(header)))}")
        for row in reader:
            line = reader.line_num
            require(len(samples) < MAX_ROWS, f"{path}: row budget exceeded")
            require(None not in row and None not in row.values(),
                    f"{path}:{line}: wrong CSV field count")
            ms = decimal(row["ms"], path, line, "ms", 0x7FFFFFFF)
            counter = decimal(row["counter"], path, line, "counter", 0xFFFFFFFF)
            manager = decimal(row["manager"], path, line, "manager", 0xFFFFFFFF)
            walk = decimal(row["walk"], path, line, "walk", 1)
            pool_ok = decimal(row["pool_ok"], path, line, "pool_ok", 1)
            require(not pool_ok or walk, f"{path}:{line}: pool_ok without successful walk")
            if previous is not None:
                require(ms > previous[0] and counter >= previous[1],
                        f"{path}:{line}: non-increasing ms or decreasing counter")
            previous = (ms, counter)
            key = (ms, counter, manager)
            require(key not in samples, f"{path}:{line}: duplicate sample identity")
            samples[key] = (line, bool(walk), bool(pool_ok))
    require(samples, f"{path}: no scene samples")
    return samples


def validate_pool(snapshot, path, line):
    manager = hex_address(snapshot.get("manager"), path, line, "manager")
    base = hex_address(snapshot.get("base"), path, line, "base")
    capacity = snapshot.get("capacity")
    examples = snapshot.get("examples")
    pool = snapshot.get("pool")
    require(type(capacity) is int and 0 < capacity <= 8192,
            f"{path}:{line}: invalid record capacity")
    require(isinstance(examples, list) and len(examples) <= capacity,
            f"{path}:{line}: invalid examples list")
    require(isinstance(pool, dict), f"{path}:{line}: pool is not an object")
    pool_capacity = pool.get("capacity")
    used = pool.get("used")
    keys = pool.get("regular_keys")
    require(type(pool_capacity) is int and 0 < pool_capacity <= 65535,
            f"{path}:{line}: invalid pool capacity")
    require(type(used) is int and 0 <= used <= pool_capacity,
            f"{path}:{line}: invalid used count")
    require(isinstance(keys, dict) and len(keys) <= pool_capacity,
            f"{path}:{line}: invalid regular_keys map")

    indices = {}
    for example in examples:
        require(isinstance(example, dict), f"{path}:{line}: invalid example")
        index = example.get("index")
        require(type(index) is int and 0 <= index < capacity,
                f"{path}:{line}: invalid example index")
        require(index not in indices, f"{path}:{line}: duplicate example index {index}")
        record = hex_address(example.get("record"), path, line, "example record")
        # Independent address check: the logged slot index must locate this record.
        require(base + RECORD_STRIDE * index == record,
                f"{path}:{line}: index {index} does not resolve to logged record")
        indices[index] = record

    key_indices = {}
    for raw_key, index in keys.items():
        key = decimal(raw_key, path, line, "regular key", pool_capacity - 1)
        require(str(key) == raw_key, f"{path}:{line}: non-canonical regular key")
        require(type(index) is int and 0 <= index < capacity,
                f"{path}:{line}: invalid index for key {key}")
        require(index not in key_indices.values(),
                f"{path}:{line}: multiple regular keys map to index {index}")
        key_indices[key] = index
    require(set(key_indices.values()) == set(indices),
            f"{path}:{line}: regular key map and listed record indices disagree")
    require(len(key_indices) <= used, f"{path}:{line}: more regular keys than used records")
    return manager, base, key_indices


def read_records(path, scene):
    bounded_file(path, MAX_JSONL_BYTES)
    snapshots = []
    try:
        stream = path.open(encoding="utf-8-sig")
    except OSError as exc:
        raise AuditError(f"cannot read {path}: {exc}") from exc
    with stream:
        for line, raw in enumerate(stream, start=1):
            require(len(snapshots) < MAX_ROWS, f"{path}: record budget exceeded")
            require(len(raw) <= MAX_LINE_CHARS, f"{path}:{line}: line budget exceeded")
            require(raw.strip(), f"{path}:{line}: blank JSONL line")
            try:
                snapshot = json.loads(raw, object_pairs_hook=unique_object)
            except json.JSONDecodeError as exc:
                raise AuditError(f"{path}:{line}: invalid JSON: {exc.msg}") from exc
            require(isinstance(snapshot, dict), f"{path}:{line}: expected JSON object")
            ms, counter = snapshot.get("ms"), snapshot.get("counter")
            require(type(ms) is int and 0 <= ms <= 0x7FFFFFFF,
                    f"{path}:{line}: invalid ms")
            require(type(counter) is int and 0 <= counter <= 0xFFFFFFFF,
                    f"{path}:{line}: invalid counter")
            manager_text = snapshot.get("manager")
            manager = hex_address(manager_text, path, line, "manager")
            sample_key = (ms, counter, manager)
            require(sample_key in scene,
                    f"{path}:{line}: no scene.csv sample for ms/counter/manager")
            _, walked, pool_ok = scene[sample_key]
            require(walked, f"{path}:{line}: snapshot has no successful scene walk")
            pool = snapshot.get("pool")
            require(pool is None or isinstance(pool, dict),
                    f"{path}:{line}: pool must be an object or null")
            require(pool_ok == (pool is not None),
                    f"{path}:{line}: pool presence disagrees with scene.csv pool_ok")
            base, mapping = None, None
            if pool is not None:
                checked_manager, base, mapping = validate_pool(snapshot, path, line)
                require(checked_manager == manager, f"{path}:{line}: manager changed during validation")
            snapshots.append({"line": line, "ms": ms, "counter": counter,
                              "manager": manager, "base": base, "map": mapping})
    require(snapshots, f"{path}: no record snapshots")
    return snapshots


def observed_remaps(snapshots):
    changes = []
    previous = {}
    # Track each key only at snapshots where it is explicitly present. A null
    # pool or omitted key is a gap/absence, not a removal event; report the
    # bounding observations and never claim what occurred between them.
    for snapshot in snapshots:
        if snapshot["map"] is None:
            continue
        scope = (snapshot["manager"], snapshot["base"])
        for key, index in snapshot["map"].items():
            identity = (*scope, key)
            prior = previous.get(identity)
            if prior is not None and prior["index"] != index:
                changes.append((key, prior["index"], index, prior["snapshot"], snapshot))
            previous[identity] = {"index": index, "snapshot": snapshot}
    return changes


def key_runs(snapshots, key):
    observations = []
    for snapshot in snapshots:
        if snapshot["map"] is not None and key in snapshot["map"]:
            observations.append((snapshot["counter"], snapshot["map"][key]))
    runs = []
    for counter, index in observations:
        if not runs or runs[-1]["index"] != index:
            runs.append({"index": index, "first": counter, "last": counter, "count": 1})
        else:
            runs[-1]["last"] = counter
            runs[-1]["count"] += 1
    return runs


def verify_chapter3(name, snapshots, path):
    if name != "manual-w7tvoj7n":
        return
    expected = {
        571: [(178, 47376, 55105), (0, 63081, 63783)],
        573: [(180, 47263, 54554), (1, 61988, 63783)],
    }
    for key, wanted in expected.items():
        actual = key_runs(snapshots, key)
        compact = [(run["index"], run["first"], run["last"]) for run in actual]
        require(compact == wanted,
                f"{path}: CHECKPOINT.md Chapter 3 key {key} observations differ: {compact}")


def audit(capture):
    directory = capture.resolve()
    scene_path = directory / "scene.csv"
    records_path = directory / "records.jsonl"
    scene = read_scene(scene_path)
    snapshots = read_records(records_path, scene)
    name = directory.name
    verify_chapter3(name, snapshots, records_path)
    valid_pools = sum(snapshot["map"] is not None for snapshot in snapshots)
    remaps = observed_remaps(snapshots)
    print(f"Capture: {name}; snapshots {len(snapshots)}, valid pool snapshots {valid_pools}")
    if remaps:
        for key, before_index, after_index, before, after in remaps:
            gap = after["line"] - before["line"]
            print(f"  observed key {key}: index {before_index} at counter {before['counter']} "
                  f"(ms {before['ms']}) -> index {after_index} at counter {after['counter']} "
                  f"(ms {after['ms']}); successive observations of this key, "
                  f"{gap} log lines apart")
    else:
        print("  no key-to-index changes across observed key snapshots")
    if name == "manual-w7tvoj7n":
        for key in (571, 573):
            spans = ", ".join(f"index {r['index']} counters {r['first']}-{r['last']} "
                              f"({r['count']} snapshots)" for r in key_runs(snapshots, key))
            print(f"  Chapter 3 key {key}: {spans} [CHECKPOINT.md verified]")
    print("  scene.csv cross-check: every logged snapshot matches a successful walk; "
          "pool presence matches pool_ok; record address = base + 704 * index")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="*", type=Path, default=DEFAULTS,
                        help="capture directories (default: all three Phase 6 captures)")
    args = parser.parse_args(argv)
    failed = False
    for capture in args.captures:
        try:
            audit(capture)
        except (AuditError, OSError, UnicodeError, csv.Error) as exc:
            print(f"FAIL {capture}: {exc}", file=sys.stderr)
            failed = True
    print("These are snapshots, not events: gaps bound observations but do not establish "
          "continuous membership, identity across reloads, or the operation causing a change.",
          file=sys.stderr)
    if not failed:
        print("PASS: record remap audit succeeded")
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
