"""Offline tests for pcsx2_manual.observe; no emulator or process access."""
import csv
import hashlib
import io
import struct
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
import sys

sys.path.insert(0, str(ROOT / "analysis"))
import pcsx2_manual as recorder


class FakeClock:
    def __init__(self):
        self.now = 0.0

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


class FakeEE:
    """Marker object: reads are served by the mocked pcsx2_probe.read."""


class ManualObserve(unittest.TestCase):
    def test_writes_ordered_counters_and_rejects_changed_end_clock(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            output = root / "analysis"
            output.mkdir()
            image = output / "stage2.bin"
            image_data = bytearray(max(recorder.p.SIGNATURES) - 0x100000 + 4)
            signature_values = (0x101, 0x202, 0x303, 0x404, 0x505, 0x606)
            for address, value in zip(recorder.p.SIGNATURES, signature_values):
                struct.pack_into("<I", image_data, address - 0x100000, value)
            image.write_bytes(image_data)
            iso = root / "game.iso"
            iso.write_bytes(b"fake ISO identity only")

            home = root / "home"
            log_path = home / "Documents/PCSX2/logs/emulog.txt"
            log_path.parent.mkdir(parents=True)
            log_path.write_text(
                f"isoFile open ok: {iso}\nSerial: {recorder.p.SERIAL}\n"
                "CRC: E169BAF8\nSLUS_205.00;1 with entry point at 0x00800008 is executing\n",
                encoding="utf-8",
            )

            field_values = {
                "counter": 41,
                "context": 0x505430,
                "first_child": 0x747EB0,
                "registered": 7,
                "manager": 0x5071C8,
                "selector": 3,
                "bank0": 4,
                "bank1": 5,
                "exit": 6,
                "counter_end": 41,
                "pad": 0x1234,
                "word_4f7ee0": 0x3F000000,
                "candidate_entries": 11,
                "node_visits": 12,
                "face_entries": 13,
                "face_accepts": 14,
                "clip_failures": 15,
            }
            reads = 0
            checks = [(2, address) for address in recorder.p.SIGNATURES]

            def fake_read(_ee, fields):
                nonlocal reads
                if fields == checks:
                    return signature_values
                self.assertEqual(fields, checks + list(recorder.sample_layout().values()))
                reads += 1
                sample = dict(field_values)
                # The second sampled EE tuple changed its ending clock mid-read.
                if reads == 2:
                    sample["counter_end"] = sample["counter"] + 1
                return signature_values + tuple(sample[key] for key in recorder.sample_layout())

            identity = [
                f"isoFile open ok: {iso}",
                f"Serial: {recorder.p.SERIAL}",
                "CRC: E169BAF8",
                "SLUS_205.00;1 with entry point at 0x00800008 is executing",
            ]
            clock = FakeClock()
            capture_dir = output / "capture"
            capture_dir.mkdir()
            with (
                patch.object(recorder.p, "OUT", output),
                patch.object(recorder.p, "ISO", iso),
                patch.object(recorder.p, "IMAGE_HASH", hashlib.sha256(image.read_bytes()).hexdigest()),
                patch.object(recorder.p, "SIGNATURES", tuple(a for _, a in checks)),
                patch.object(Path, "home", return_value=home),
                patch.object(recorder.tempfile, "mkdtemp", return_value=str(capture_dir)),
                patch.object(recorder.p, "read", side_effect=fake_read),
                patch.object(recorder, "records", return_value={
                    "manager": "005071C8", "linked": 1, "examples": []
                }),
                patch.object(recorder, "pool_state", return_value={"used": 1}),
                patch.object(recorder.p, "snapshot", return_value=[]),
                patch.object(recorder.time, "monotonic", side_effect=clock.monotonic),
                patch.object(recorder.time, "sleep", side_effect=clock.sleep),
                redirect_stdout(io.StringIO()) as stdout,
            ):
                recorder.observe(FakeEE(), 0.1)

            with (capture_dir / "scene.csv").open(newline="", encoding="utf-8") as stream:
                reader = csv.reader(stream)
                header = next(reader)
                rows = list(reader)

            extra = [key for key in recorder.OBSERVATIONS if key != "pad"]
            expected_header = [
                "ms", *recorder.p.FIELDS, "pad", "event", "held", "walk", "pool_ok", *extra
            ]
            self.assertEqual(header, expected_header)
            self.assertEqual(len(rows), 1, "the mismatched counter_end sample must be rejected")
            row = dict(zip(header, rows[0]))
            self.assertEqual(row["counter"], "41")
            self.assertEqual(row["counter_end"], "41")
            self.assertEqual(row["pad"], str(field_values["pad"]))
            self.assertEqual([row[key] for key in extra], [str(field_values[key]) for key in extra])
            self.assertEqual(row["walk"], "1")
            self.assertEqual(row["pool_ok"], "1")
            self.assertTrue((capture_dir / "identity.txt").is_file())
            self.assertIn("1 samples; 1 accepted walks; 1 rejected clock/context", stdout.getvalue())
            self.assertEqual(reads, 2)


if __name__ == "__main__":
    unittest.main()
