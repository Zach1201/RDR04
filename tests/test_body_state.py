"""Synthetic, hand-calculated transitions; these are not live parity evidence."""
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_body_state as checker
import capture_body_state as capture
import check_motion_capture as motion


def bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def pair(pc="003EDE40", call=1, body="00DED660"):
    words = [0] * 108
    words[-1] = "0050C868"
    for offset in (0x04, 0x60, 0x70, 0x80):
        words[offset // 4] = bits(1)
    words[0x20 // 4] = bits(100)
    words[0x28 // 4] = bits(2)
    meta = dict(pc=pc, call=call, body=body, manager="00DCB8B0", counter=12,
                holder="00DED5C0")
    entry = dict(meta, phase="entry", words=words, ms=50)
    after = dict(meta, phase="return", words=words.copy(), ms=51)
    if pc in ("003EDE40", "003EDD08"):
        entry["dt_bits"] = "3F000000"
        after["words"][0x40 // 4] = bits(2)
        after["words"][0x84 // 4] = bits(1)
    if pc in ("003EDE40", "003EDD08", "003F0120"):
        after["words"][0x1A8 // 4] = 1
    return entry, after


class BodyStateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.directory = Path(tmp.name)
        cls.exe = checker.build(cls.directory)

    def check(self, rows, expected, *messages, name="body_state.jsonl"):
        path = self.directory / name
        path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
        output = StringIO()
        with redirect_stdout(output), redirect_stderr(output):
            if expected == 2:
                status = checker.main([str(path)])
            else:
                status = checker.compare(self.directory, self.exe)
        self.assertEqual(status, expected, output.getvalue())
        for text in messages:
            self.assertIn(text, output.getvalue())

    def test_interleaved_same_tick(self):
        a, b = pair()
        c, d = pair("003F0120", 2, "00DED920")
        c["words"][0xC0 // 4] = bits(3)
        d["words"][0xD8 // 4] = bits(3)
        self.check([a, c, d, b], 0, "MATCH call=1", "MATCH call=2", "body=00DED920")

    def test_motion_snapshots_nonzero_forces_before_pending_and_child_return(self):
        body = [0]*107+[0x513D10]
        body[0x40//4] = bits(3)
        body[0x4C//4] = bits(-2)
        body[0x6C//4] = bits(1)
        body[0x84//4] = bits(8)
        body[0xF0//4] = bits(2)
        body[0x1A4//4] = bits(.125)
        params = [1]+[0]*5+[bits(2), bits(4), 0, bits(5), 0, 1]
        returned = [0]*107+[0x513D10]
        returned[0xD8//4] = bits(7)
        packet = [0xD00000, bits(.5), bits(.375), 0, *params, *body, *returned, *([0]*216)]
        def run():
            job = ({"call": 1}, None, " ".join(f"{v:08X}" for v in packet)+"\n")
            return motion.run_probe(self.exe, None, [job], "motion")[0]
        result = run()
        self.assertEqual(result[0xE4//4], bits(7))
        self.assertEqual(result[0xD8//4], 0)
        self.assertEqual(result[216+0x84//4], 0)
        self.assertEqual(result[216+36:216+42], [bits(x) for x in (-6, -5, 0, 8, 0, 5)])
        self.assertEqual(result[324+36], bits(-4))
        packet[2] = bits(.5)
        with self.assertRaisesRegex(ValueError, "rejection"):
            run()

    def test_ordinary_derived_projection_and_target(self):
        body = [0]*107+[0x513D10]
        body[1] = bits(.5)
        body[0xA8//4:0xA8//4+3] = [bits(x) for x in (4, 5, 6)]
        packet = [0x49BB30, 0xD00000, bits(.5), 0x3F0048, 0, 0, 0, *body,
                  bits(1), 0, 0, 0, 0, 0, 2, 0xFFFFFFFF]
        def run():
            job = ({"call": 1}, None, " ".join(f"{v:08X}" for v in packet)+"\n")
            return motion.run_probe(self.exe, None, [job], "derived")[0]
        result = run()
        self.assertEqual(result[10:13], [0, bits(5), bits(6)])
        self.assertEqual(result[16:19], [0, bits(2.5), bits(3)])
        self.assertEqual(result[108:], packet[-8:])
        packet[3] = 0x3F0120
        with self.assertRaisesRegex(ValueError, "rejection"):
            run()

    def test_integrated_motion_computes_child_and_rejects_unsupported_paths(self):
        body = [0]*107+[0x513D10]
        for off in (8, 12, 16, 20, 24, 28, 0x60, 0x70, 0x80):
            body[off//4] = bits(1)
        body[0x24//4] = bits(100)
        body[0xB4//4] = bits(.0005)
        body[0xB8//4] = bits(2)
        params = [1]+[0]*10+[1]
        packet = [0xD00000, bits(.5), bits(.5), 7, *params, *body,
                  *([0xDEADBEEF]*324), 0, bits(1), 0, bits(1), 0, 0, 0, 1]
        def run():
            job = ({"call": 1}, None, " ".join(f"{v:08X}" for v in packet)+"\n")
            return motion.run_probe(self.exe, None, [job], "integrated")[0]
        result = run()
        for off in (0x34, 0x4C):
            self.assertEqual(result[108+off//4:111+off//4], [bits(.0005), 0, 0])
        self.assertEqual(result[108+0x1A8//4], 1)
        self.assertEqual(result[108+0xB4//4], 0)
        self.assertEqual(result[0x4C//4], bits(.0005))
        for index, value in ((-2, 1), (-1, 3), (16+0xCC//4, bits(.002)),
                             (-5, 0x7FC00000), (16+107, 0x50C868)):
            before = packet[index]
            packet[index] = value
            with self.subTest(index=index), self.assertRaisesRegex(ValueError, "rejection"):
                run()
            packet[index] = before

    def test_constructor(self):
        a, b = pair("003ED3B8")
        a.update(words=[0xDEADBEEF]*108, stop_pc=0x3ED3DC)
        b.update(words=[0]*108, stop_pc=0x3ED454)
        for i in range(8):
            b["words"][i] = bits(1)
        b["words"][8:10] = [bits(500), bits(5)]
        for off in (0x60, 0x70, 0x80):
            b["words"][off//4] = bits(1)
        for off in (0x58, 0x5C, 0x10C):
            b["words"][off//4] = 0xDEADBEEF
        for off in (0x108, 0x1A0):
            b["words"][off//4] = 0xDEADBE00
        b["words"][-1] = 0x50C868
        self.check([a, b], 0, "MATCH")
        self.check([a, dict(b, stop_pc=a["stop_pc"])], 2, "stop_pc")

    def test_step_remaining_time_and_pending_force(self):
        a, b = pair("003EDD08")
        a["words"][0x1A4 // 4] = bits(.25)
        a["words"][0xF0 // 4] = bits(8)
        b["words"][0x28 // 4] = b["words"][0x40 // 4] = bits(4)
        self.check([a, b], 0, "MATCH")
        a["body_slots"] = {"24": "0049BB30"}
        self.check([a, b], 2, "unmapped", "0050C88C")

    def test_partial_restores_force_and_defers_publication(self):
        a, b = pair("003EE270")
        a["dt_bits"] = bits(.25)
        for row in (a, b):
            row["words"][0x90//4] = bits(2)
            row["words"][0x94//4] = bits(-0.0)
            row["words"][0xE4//4] = bits(7)
        a["words"][0xF0//4] = bits(6)
        a["words"][0x108//4] = 0xABCDEF01
        a["words"][0x1A4//4] = bits(.125)
        a["words"][0xC0//4] = bits(.5)
        a["words"][0xD8//4] = bits(3)
        b["words"][0x108//4] = 0xABCDEF00
        b["words"][0x1A4//4] = bits(.375)
        b["words"][0x1A8//4] = 1
        b["words"][0x28//4] = b["words"][0x40//4] = bits(4)
        b["words"][0x84//4] = bits(1.5)
        b["words"][0xD8//4] = bits(3.5)
        self.check([a, b], 0, "MATCH")
        self.check([dict(a, body_slots={"24": 0x49BB30}), b], 2, "unmapped")
        # A final dt no greater than the accumulated time skips integration.
        c = dict(b, phase="entry", call=2, dt_bits=bits(.25))
        d = dict(b, call=2, words=b["words"].copy())
        d["words"][0xD8//4] = d["words"][0x1A4//4] = 0
        d["words"][0xE4//4] = bits(3.5)
        self.check([a, b, dict(c, pc="003EDD08"), dict(d, pc="003EDD08")], 0,
                   "MATCH call=1", "MATCH call=2")

    def test_partial_rejects_nonfinite_arithmetic(self):
        for left, right in ((0x90, 0xF0), (0x1A4, None)):
            a, b = pair("003EE270")
            a["dt_bits"] = 0x7F7FFFFF if right is None else bits(.25)
            a["words"][left//4] = 0x7F7FFFFF
            if right is not None:
                a["words"][right//4] = 0x7F7FFFFF
            self.check([a, b], 2, "native rejection")

    def test_pool_identity(self):
        stops = [dict(call=i, counter=3128, counter_end=3128, manager=capture.MANAGER,
                      body=r+0xC0, record=r, pc=checker.CONSTRUCTOR, stop_pc=pc, phase=phase)
                 for i, r in enumerate(capture.RECORDS, 1)
                 for phase, pc in zip(("entry", "return"), capture.PCS)]
        capture.verify_pool_identities(stops)
        for key in ("record", "body", "manager", "call", "stop_pc", "counter_end"):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "identity at stop 1"):
                capture.verify_pool_identities([dict(stops[0], **{key: 0}), *stops[1:]])

    def test_nonfinite_dt(self):
        a, b = pair()
        for dt in (0x7F800000, 0xFF800000, 0x7FC00001):
            self.check([dict(a, dt_bits=dt), b], 2, "nonfinite dt_bits")

    def test_cap_and_bit_diffs(self):
        a, b = pair("003F0048")
        for row in (a, b):
            row["words"][0x20 // 4] = bits(1)
        a["words"][0x40 // 4] = bits(2)
        b["words"][0x40 // 4] = b["words"][0x28 // 4] = bits(1)
        self.check([a, b], 0, "MATCH")
        b["words"][0x84 // 4] = bits(-0.0)
        b["words"][0x40 // 4] = bits(3)
        self.check([a, b], 1, "DIFF call=1", "+0x040 velocity[0]", "+0x084 position[0]",
                   "captured=80000000 native=00000000")

    def test_unmapped_seed(self):
        a, b = pair("003F0120")
        a["words"][0x1A8 // 4] = 512
        self.check([a, b], 2, "00770D30")
        a["seed"] = 0
        b["words"][0x1A8 // 4] = 0
        self.check([a, b], 0, "MATCH")

    def test_angular_cap(self):
        a, b = pair("003EFD88")
        for row in (a, b):
            for offset in (0x08, 0x14, 0x24):
                row["words"][offset // 4] = bits(1)
        a["words"][0x34 // 4] = bits(2)
        b["words"][0x34 // 4] = b["words"][0x4C // 4] = bits(1)
        self.check([a, b], 0, "MATCH")

    def test_bad_pair(self):
        for key, value in (("body", "00DED920"), ("holder", "00DED5C4"),
                           ("manager", 0xDC0000), ("counter", 13), ("pc", "003EDD08"),
                           ("ms", 45), ("counter_end", 14)):
            with self.subTest(key=key):
                a, b = pair()
                b[key] = value
                self.check([a, b], 2, key.split("_")[0])

    def test_missing_or_malformed(self):
        a, b = pair()
        self.check([], 2, "no paired")
        self.check([a], 2, "missing return")
        self.check([b], 2, "unmatched return")
        self.check([a, b, a, b], 2, "duplicate")
        self.check([dict(a, words=[0]), b], 2, "108 body words")
        self.check([dict(a, pc="0049BB30"), dict(b, pc="0049BB30")], 2, "unsupported PC")
        del a["dt_bits"]
        self.check([a, b], 2, "dt_bits")
        b["words"][1] = True
        self.check([a, b], 2, "word +0x004")

    def test_manual_identity_only(self):
        self.check([dict(counter=12, manager="00DCB8B0", examples=[dict(body="00DED660")])],
                   2, "body=00DED660", "need body_state.jsonl", name="records.jsonl")


if __name__ == "__main__":
    unittest.main()
