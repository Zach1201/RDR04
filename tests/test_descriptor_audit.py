"""Synthetic, offline tests for the optional descriptor-head JSONL audit."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))

import check_descriptor_heads as descriptor_audit  # noqa: E402
from check_descriptor_heads import AuditError, CATEGORIES, audit  # noqa: E402


EMPTY = 0xFFFF


def snapshot(groups=None, *, counter=12, manager="00100000"):
    return {"counter": counter, "manager": manager, "groups": groups or []}


def group(index, row, values=None):
    heads = {key: EMPTY for key in CATEGORIES}
    heads.update(values or {})
    return {"group": index, "row": row, "heads": heads}


class DescriptorAuditTests(unittest.TestCase):
    def test_required_observations_distinguish_missing_groups_from_empty_heads(self):
        with tempfile.TemporaryDirectory() as directory, patch("builtins.print"):
            path = Path(directory) / "descriptor_heads.jsonl"
            args = ["--require-observed", str(path)]
            self.assertEqual(descriptor_audit.main(args), 2)
            for records in ([], [snapshot([])]):
                self.write_jsonl(path, records)
                self.assertEqual(descriptor_audit.main(args), 2)
                self.assertEqual(descriptor_audit.main([str(path)]), 0)
            self.write_jsonl(path, [snapshot([group(0, 0)])])
            self.assertEqual(descriptor_audit.main(args), 0)

    def write_jsonl(self, path, records):
        path.write_text("".join(json.dumps(record) + "\n" for record in records),
                        encoding="utf-8")

    def test_plus_40_plus_50_summarize_head_categories_across_all_groups(self):
        groups = [group(0, 0, {"02": 100}), group(1, 1, {"04": 200})]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "descriptor_heads.jsonl"
            self.write_jsonl(path, [snapshot(groups)])
            report = audit(path)

        self.assertEqual(report["status"], "observed")
        self.assertEqual(report["source"], "present")
        self.assertEqual((report["snapshots"], report["groups"]), (1, 2))
        self.assertEqual(report["categories"]["02"],
                         {"observations": 2, "populated": 1, "state": "populated"})
        self.assertEqual(report["categories"]["04"]["populated"], 1)
        self.assertEqual(report["categories"]["00"]["state"], "empty")
        self.assertEqual(report["manager_categories"]["+40"], {
            "head_offset": "02", "pool_base_offset": "+44", "observations": 2,
            "populated": 1, "values": [100], "state": "populated"})
        self.assertEqual(report["manager_categories"]["+50"], {
            "head_offset": "04", "pool_base_offset": "+54", "observations": 2,
            "populated": 1, "values": [200], "state": "populated"})

    def test_absent_zero_observations_and_observed_empty_are_distinct(self):
        with tempfile.TemporaryDirectory() as directory:
            absent = Path(directory) / "missing.jsonl"
            absent_report = audit(absent)
            empty = Path(directory) / "empty.jsonl"
            empty.write_bytes(b"")
            empty_report = audit(empty)
            zero = Path(directory) / "zero.jsonl"
            self.write_jsonl(zero, [snapshot([])])
            zero_report = audit(zero)
            categories = Path(directory) / "categories.jsonl"
            self.write_jsonl(categories, [snapshot([group(0, 0)])])
            observed_report = audit(categories)

        for report in (absent_report, empty_report, zero_report):
            self.assertEqual(report["status"], "unobserved")
            self.assertTrue(all(report["categories"][key]["state"] == "unobserved"
                                for key in CATEGORIES))
            self.assertEqual(report["manager_categories"]["+40"]["state"], "unobserved")
        self.assertEqual(absent_report["source"], "absent")
        self.assertEqual(empty_report["source"], "empty_file")
        self.assertEqual(zero_report["source"], "present")
        self.assertEqual(observed_report["status"], "observed")
        self.assertEqual(observed_report["categories"]["02"],
                         {"observations": 1, "populated": 0, "state": "empty"})
        self.assertEqual(observed_report["manager_categories"]["+40"]["state"], "empty")

    def test_accepts_uint32_counters_and_repeated_rows_with_identical_heads(self):
        repeated = [group(0, 0, {"02": 7}), group(1, 0, {"02": 7}),
                    group(2, 1, {"04": 8})]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "capture.jsonl"
            self.write_jsonl(path, [snapshot(repeated, counter=0xFFFFFFFF)])
            report = audit(path)
        self.assertEqual(report["snapshots"], 1)
        self.assertEqual(report["categories"]["02"]["observations"], 3)
        self.assertEqual(report["manager_categories"]["+40"]["values"], [7])

    def test_rejects_inconsistent_repeated_rows(self):
        rows = [group(0, 0, {"02": 7}), group(1, 0, {"02": 8})]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "inconsistent.jsonl"
            self.write_jsonl(path, [snapshot(rows)])
            with self.assertRaisesRegex(AuditError, "inconsistent heads"):
                audit(path)

    def test_accepts_row_zero_and_one_but_rejects_out_of_table_rows(self):
        for row in (0, 1, 4095):
            with self.subTest(row=row), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "row.jsonl"
                self.write_jsonl(path, [snapshot([group(0, row)])])
                self.assertEqual(audit(path)["status"], "observed")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad-row.jsonl"
            self.write_jsonl(path, [snapshot([group(0, 4096)])])
            with self.assertRaises(AuditError):
                audit(path)

    def test_manager_must_satisfy_recorder_pointer_bounds(self):
        for manager in ("00100000", "01FFFF1C"):
            with self.subTest(manager=manager), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "manager.jsonl"
                self.write_jsonl(path, [snapshot([], manager=manager)])
                self.assertEqual(audit(path)["status"], "unobserved")
        for manager in ("000FFFFC", "02000000", "00100001"):
            with self.subTest(manager=manager), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "bad-manager.jsonl"
                self.write_jsonl(path, [snapshot([], manager=manager)])
                with self.assertRaisesRegex(AuditError, "pointer bounds"):
                    audit(path)

    def test_rejects_invalid_snapshot_schemas_and_scalars(self):
        invalid = [
            {},
            snapshot(counter=True),
            snapshot(counter=0x100000000),
            snapshot(manager="0010000a"),
            snapshot([{"group": 0, "row": 2, "heads": {}}]),
            snapshot([group(1, 2)]),
            snapshot([group(0, 2, {"00": True})]),
            snapshot([group(0, 2, {"00": 65536})]),
            snapshot([group(0, 2), group(2, 3)]),
            snapshot([group(i, i) for i in range(75)] + [group(75, 75)]),
        ]
        for item in invalid:
            with self.subTest(item=item), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "bad.jsonl"
                path.write_text(json.dumps(item) + "\n", encoding="utf-8")
                with self.assertRaises(AuditError):
                    audit(path)

    def test_rejects_malformed_json_blank_lines_and_duplicate_keys(self):
        inputs = (b"{nope}\n", b"\n", b'{"counter":1,"counter":2}\n')
        for data in inputs:
            with self.subTest(data=data), tempfile.TemporaryDirectory() as directory:
                path = Path(directory) / "bad.jsonl"
                path.write_bytes(data)
                with self.assertRaises(AuditError):
                    audit(path)

    def test_readline_and_total_file_limits_are_enforced(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "long-line.jsonl"
            self.write_jsonl(path, [snapshot([])])
            with patch.object(descriptor_audit, "MAX_LINE_BYTES", 16):
                with self.assertRaisesRegex(AuditError, "line 1: exceeds"):
                    audit(path)
            path.write_bytes(b" " * 33)
            with patch.object(descriptor_audit, "MAX_FILE_BYTES", 32):
                with self.assertRaisesRegex(AuditError, "byte limit"):
                    audit(path)


if __name__ == "__main__":
    unittest.main()
