"""Offline tests for the manual recorder's extra counters and validation."""
import csv
import io
import json
import struct
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

import check_manual_capture as validator

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "analysis"))
import pcsx2_manual as recorder


class ManualCapture(unittest.TestCase):
    def test_counter_sources(self):
        layout = recorder.sample_layout()
        self.assertEqual((next(iter(layout)), next(reversed(layout))), ("counter", "counter_end"))
        image = (ROOT / "analysis/stage2.bin").read_bytes()
        stores = (0x2acb18, 0x2acc88, 0x2acd70, 0x2acdf4, 0x2acbd0)
        for key, pc in zip(validator.BRANCHES, stores):
            word, = struct.unpack_from("<I", image, pc-0x100000)
            self.assertEqual(word >> 26, 43)  # sw
            self.assertEqual(layout[key], (2, 0x4f0000 + (word & 65535)))

    def test_intervals(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            with (path / "records.jsonl").open("w") as records:
                for i, manager in enumerate((16, 16, 16, 32, 32)):
                    print(json.dumps(dict(ms=i*60, counter=i, manager=f"{manager:X}")), file=records)
            header = validator.REQUIRED_COLUMNS + validator.BRANCHES
            rows = []
            for i, value in enumerate((100, 103, 1, 200, 202)):
                row = dict.fromkeys(header, 0)
                row.update(ms=i*60, counter=i, counter_end=i, context=validator.CONTEXT,
                           manager=16 if i < 3 else 32, walk=1, word_4f7ee0=0x3f000000,
                           face_entries=value)
                rows.append(row)

            def validate():
                with (path / "scene.csv").open("w", newline="") as stream:
                    writer = csv.DictWriter(stream, fieldnames=header)
                    writer.writeheader()
                    writer.writerows(rows)
                with redirect_stdout(io.StringIO()) as output:
                    validator.summarize(path)
                return output.getvalue()

            report = validate()
            self.assertIn("Comparable intervals: 2/4", report)
            self.assertIn("face_entries: 5", report)
            for key, bad in (("face_entries", -1), ("counter_end", 42), ("pad", 65536),
                             ("walk", 0), ("word_4f7ee0", 0)):
                original = rows[0][key]
                rows[0][key] = bad
                with self.assertRaises(validator.CaptureError):
                    validate()
                rows[0][key] = original


if __name__ == "__main__":
    unittest.main()
