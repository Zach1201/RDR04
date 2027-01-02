"""Synthetic offline tests for descriptor-to-scene multiset alignment."""
import csv
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))

import check_descriptor_alignment as alignment  # noqa: E402
import check_manual_capture as manual_capture  # noqa: E402


MANAGER = 0x00100000
OTHER_MANAGER = 0x00100004
COUNTER = 12
EMPTY = 0xFFFF


def snapshot(manager=MANAGER, counter=COUNTER):
    return {
        "counter": counter,
        "manager": f"{manager:08X}",
        "groups": [{
            "group": 0,
            "row": 0,
            "heads": {key: EMPTY for key in ("00", "02", "04", "06", "08")},
        }],
    }


class DescriptorAlignmentTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.capture = Path(self.temp.name)
        self.scene_path = self.capture / "scene.csv"
        self.descriptor_path = self.capture / "descriptor_heads.jsonl"

    def tearDown(self):
        self.temp.cleanup()

    def write_scene(self, keys):
        with self.scene_path.open("w", newline="", encoding="utf-8") as stream:
            writer = csv.DictWriter(stream, fieldnames=manual_capture.REQUIRED_COLUMNS)
            writer.writeheader()
            for index, (manager, counter) in enumerate(keys, start=1):
                row = {name: "0" for name in manual_capture.REQUIRED_COLUMNS}
                row.update({
                    "ms": str(index * 10),
                    "counter": str(counter),
                    "context": str(manual_capture.CONTEXT),
                    "manager": str(manager),
                    "counter_end": str(counter),
                    "walk": "1",
                    "pool_ok": "1",
                })
                writer.writerow(row)

    def write_descriptors(self, snapshots):
        self.descriptor_path.write_text(
            "".join(json.dumps(item) + "\n" for item in snapshots), encoding="utf-8")

    def test_valid_repeats_respect_multiplicity_without_requiring_full_sampling(self):
        self.write_scene([(MANAGER, COUNTER), (MANAGER, COUNTER),
                          (OTHER_MANAGER, COUNTER + 1)])
        self.write_descriptors([snapshot(), snapshot()])

        report = alignment.cross_check(self.capture)

        self.assertEqual(report["status"], "aligned")
        self.assertEqual(report["scene_rows"], 3)
        self.assertEqual(report["scene_manager_counter_keys"], 2)
        self.assertEqual(report["descriptor_manager_counter_keys"], 1)
        self.assertEqual(report["descriptor_snapshots"], 2)
        self.assertEqual(report["descriptor_groups"], 2)
        self.assertEqual(report["matched_snapshots"], 2)
        self.assertEqual(report["scene_rows_without_descriptor"], 1)

    def test_rejects_missing_descriptor_file(self):
        self.write_scene([(MANAGER, COUNTER)])

        with self.assertRaisesRegex(alignment.AlignmentError, "missing"):
            alignment.cross_check(self.capture)

    def test_rejects_empty_file_and_snapshots_without_group_data(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.descriptor_path.write_bytes(b"")
        with self.assertRaisesRegex(alignment.AlignmentError, "no descriptor snapshots"):
            alignment.cross_check(self.capture)

        self.write_descriptors([{**snapshot(), "groups": []}])
        with self.assertRaisesRegex(alignment.AlignmentError, "no descriptor group data"):
            alignment.cross_check(self.capture)

    def test_rejects_malformed_descriptor_json(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.descriptor_path.write_text("{not json}\n", encoding="utf-8")

        with self.assertRaisesRegex(alignment.AlignmentError, "invalid UTF-8 JSON"):
            alignment.cross_check(self.capture)

    def test_rejects_unmatched_manager_counter_pair(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.write_descriptors([snapshot(OTHER_MANAGER, COUNTER)])

        with self.assertRaisesRegex(alignment.AlignmentError, "unmatched snapshot"):
            alignment.cross_check(self.capture)

    def test_rejects_wrong_counter_for_same_manager(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.write_descriptors([snapshot(counter=COUNTER + 1)])
        with self.assertRaisesRegex(alignment.AlignmentError, "unmatched snapshot"):
            alignment.cross_check(self.capture)

    def test_scene_size_and_encoding_are_checked(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.write_descriptors([snapshot()])
        with patch.object(alignment, "MAX_CSV_BYTES", 1):
            with self.assertRaisesRegex(alignment.AlignmentError, "byte limit"):
                alignment.cross_check(self.capture)
        self.scene_path.write_bytes(b"\xff")
        with self.assertRaisesRegex(alignment.AlignmentError, "cannot read"):
            alignment.cross_check(self.capture)

    def test_rejects_excess_duplicate_snapshots(self):
        self.write_scene([(MANAGER, COUNTER)])
        self.write_descriptors([snapshot(), snapshot()])

        with self.assertRaisesRegex(alignment.AlignmentError, "excess duplicate"):
            alignment.cross_check(self.capture)


if __name__ == "__main__":
    unittest.main()
