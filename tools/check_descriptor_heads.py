#!/usr/bin/env python3
"""Offline, bounded audit for optional ``descriptor_heads.jsonl`` captures.

The accepted shape is the output of ``analysis/pcsx2_manual.py``'s
``descriptor_heads`` function. Local project evidence sets the limits and
semantics: pcsx2_manual.py bounds snapshots to 75 groups and a 4096-row table;
pcsx2_probe.pointer bounds manager pointers to aligned EE addresses in
[0x100000, 0x2000000); pcsx2_scene.py maps group indices to rows and treats
0xFFFF as an empty-chain sentinel. Its +40/+50 manager categories correspond
to descriptor head byte offsets 02/+44 pool base and 04/+54 pool base.
No emulator or project data is changed.

Usage: python tools/check_descriptor_heads.py [path/to/descriptor_heads.jsonl]
"""
import argparse
import json
import re
import sys
from pathlib import Path

MAX_FILE_BYTES = 128 * 1024 * 1024  # Enough for a 10-minute optional capture.
MAX_LINE_BYTES = 64 * 1024
MAX_LINES = 100_000
MAX_GROUPS = 75
MAX_TABLE_ROWS = 4096
EMPTY_HEAD = 0xFFFF
CATEGORIES = ("00", "02", "04", "06", "08")
FOCUSED_MANAGER_CATEGORIES = {"+40": ("02", "+44"), "+50": ("04", "+54")}
MANAGER_RE = re.compile(r"[0-9A-F]{8}\Z")


class AuditError(ValueError):
    """Input is malformed or outside the bounded local evidence schema."""


def _object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise AuditError(f"duplicate JSON key: {key!r}")
        result[key] = value
    return result


def _integer(value, name, low, high):
    if type(value) is not int or not low <= value <= high:
        raise AuditError(f"{name} must be an integer in [{low}, {high}]")
    return value


def _manager_pointer(value):
    address = int(value, 16)
    return 0x100000 <= address <= 0x2000000 - 0xE4 and address % 4 == 0


def validate_snapshot(snapshot, line_number):
    prefix = f"line {line_number}: "
    if not isinstance(snapshot, dict) or set(snapshot) != {"counter", "manager", "groups"}:
        raise AuditError(prefix + "snapshot must contain exactly counter, manager, groups")
    try:
        _integer(snapshot["counter"], "counter", 0, 0xFFFFFFFF)
        manager = snapshot["manager"]
        if not isinstance(manager, str) or not MANAGER_RE.fullmatch(manager):
            raise AuditError("manager must be eight uppercase hexadecimal digits")
        if not _manager_pointer(manager):
            raise AuditError("manager must satisfy aligned EE pointer bounds for size 0xE4")
        groups = snapshot["groups"]
        if not isinstance(groups, list) or len(groups) > MAX_GROUPS:
            raise AuditError(f"groups must be a list of at most {MAX_GROUPS} mapped groups")
        row_heads = {}
        for index, group in enumerate(groups):
            if not isinstance(group, dict) or set(group) != {"group", "row", "heads"}:
                raise AuditError(f"groups[{index}] must contain exactly group, row, heads")
            _integer(group["group"], f"groups[{index}].group", 0, MAX_GROUPS - 1)
            if group["group"] != index:
                raise AuditError("mapped group identifiers must be contiguous and ordered from 0")
            row = _integer(group["row"], f"groups[{index}].row", 0, MAX_TABLE_ROWS - 1)
            heads = group["heads"]
            if not isinstance(heads, dict) or set(heads) != set(CATEGORIES):
                raise AuditError(f"groups[{index}].heads must contain exactly {', '.join(CATEGORIES)}")
            for category in CATEGORIES:
                _integer(heads[category], f"groups[{index}].heads[{category}]", 0, EMPTY_HEAD)
            values = tuple(heads[key] for key in CATEGORIES)
            if row in row_heads and row_heads[row] != values:
                raise AuditError(f"repeated mapped descriptor row {row} has inconsistent heads")
            row_heads[row] = values
    except AuditError as exc:
        raise AuditError(prefix + str(exc)) from exc
    return snapshot


def _category_report(counts):
    return {key: {**value, "state": (
        "unobserved" if value["observations"] == 0 else
        "populated" if value["populated"] else "empty")}
        for key, value in counts.items()}


def iter_snapshots(path):
    """Stream validated snapshots under the same budgets for every audit."""
    if not path.is_file():
        raise AuditError(f"not a regular file: {path}")
    if path.stat().st_size > MAX_FILE_BYTES:
        raise AuditError(f"file exceeds {MAX_FILE_BYTES} byte limit")

    lines = consumed = 0
    with path.open("rb") as source:
        while True:
            raw = source.readline(MAX_LINE_BYTES + 1)
            if not raw:
                break
            lines += 1
            consumed += len(raw)
            if consumed > MAX_FILE_BYTES:
                raise AuditError(f"file exceeds {MAX_FILE_BYTES} byte limit")
            if lines > MAX_LINES:
                raise AuditError(f"file exceeds {MAX_LINES} line limit")
            if len(raw) > MAX_LINE_BYTES:
                raise AuditError(f"line {lines}: exceeds {MAX_LINE_BYTES} byte limit")
            if not raw.strip():
                raise AuditError(f"line {lines}: blank JSONL line")
            try:
                text = raw.decode("utf-8")
                item = json.loads(text, object_pairs_hook=_object,
                                  parse_constant=lambda value: (_ for _ in ()).throw(
                                      AuditError(f"invalid JSON constant {value}")))
            except (ValueError, RecursionError) as exc:
                raise AuditError(f"line {lines}: invalid UTF-8 JSON: {exc}") from exc
            yield validate_snapshot(item, lines)


def audit(path):
    """Audit a file and return an aggregate report without retaining its rows."""
    path = Path(path)
    category_counts = {key: {"observations": 0, "populated": 0} for key in CATEGORIES}
    focused = {name: {"head_offset": category, "pool_base_offset": pool,
                      "observations": 0, "populated": 0, "values": [],
                      "state": "unobserved"}
               for name, (category, pool) in FOCUSED_MANAGER_CATEGORIES.items()}
    if not path.exists():
        return {"status": "unobserved", "source": "absent", "snapshots": 0, "groups": 0,
                "categories": _category_report(category_counts),
                "manager_categories": focused}
    snapshots = total_groups = 0
    seen = {name: set() for name in focused}
    for item in iter_snapshots(path):
        snapshots += 1
        total_groups += len(item["groups"])
        for group in item["groups"]:
            for category in CATEGORIES:
                value = group["heads"][category]
                counts = category_counts[category]
                counts["observations"] += 1
                if value != EMPTY_HEAD:
                    counts["populated"] += 1
            for name, (category, _pool) in FOCUSED_MANAGER_CATEGORIES.items():
                value = group["heads"][category]
                summary = focused[name]
                summary["observations"] += 1
                if value != EMPTY_HEAD:
                    summary["populated"] += 1
                    if value not in seen[name]:
                        seen[name].add(value)
                        summary["values"].append(value)

    for name, summary in focused.items():
        summary["state"] = ("unobserved" if not summary["observations"] else
                             "populated" if summary["populated"] else "empty")
    source_state = "empty_file" if not snapshots else "present"
    return {"status": "observed" if total_groups else "unobserved",
            "source": source_state, "snapshots": snapshots, "groups": total_groups,
            "categories": _category_report(category_counts),
            "manager_categories": focused}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", nargs="?", type=Path, default=Path("descriptor_heads.jsonl"),
                        help="optional JSONL capture (default: ./descriptor_heads.jsonl)")
    parser.add_argument("--require-observed", action="store_true",
                        help="fail if no mapped groups were sampled, even in a nonempty file")
    args = parser.parse_args(argv)
    try:
        report = audit(args.path)
        if args.require_observed and report["status"] != "observed":
            raise AuditError("no mapped groups observed")
    except (OSError, AuditError) as exc:
        print(f"descriptor-head audit failed: {exc}", file=sys.stderr)
        return 2
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
