"""Synthetic timing events; no game data, images or emulator required."""

from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_loop_cadence as timing


def sample(tick, stop=0):
    cycles = timing.EE_HZ // 30
    raw, = struct.unpack("<I", struct.pack("<f", 1 / 30))
    count = (0xFFFFFFFF - cycles // 2 + cycles * tick) & 0xFFFFFFFF
    return timing.Sample(stop, 3570 + tick, 2 * tick + 10, tick + 10,
                         2, 2, 2, count, 48, 0x100000, 0x505430, raw)


class LoopCadenceTests(unittest.TestCase):
    def test_wrap_and_raw_delta(self):
        self.assertAlmostEqual(timing.seconds_between(sample(0), sample(1)), 1 / 30)
        with self.assertRaises(ValueError):
            timing.seconds_between(sample(0), sample(1)._replace(raw=0x7FC00000))

    def test_async_observations(self):
        rows = [sample(tick) for tick in range(26, 191)]
        rows.insert(1, rows[0]._replace(blank=rows[0].blank + 1, wait=1))
        self.assertEqual(len(timing.check_running(rows)), 164)
        for change in (dict(stop=1), dict(count=1), dict(submit=1), dict(blank=1)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                timing.check_running([rows[0], rows[1]._replace(**change), *rows[2:]])
        with self.assertRaises(ValueError):
            timing.check_running(rows[:6] + rows[7:])

    def test_frozen_event_order(self):
        rows, pcs = [], {}
        for tick in range(10):
            for pc, blank, done, wait in (
                    (timing.VBLANK, 0, 0, 2), (timing.VBLANK, 1, 0, 1),
                    (timing.RELOAD, 1, 0, 2), (timing.SUBMIT, 1, 1, 2),
                    (timing.LOOP, 1, 1, 2)):
                r = sample(tick, len(rows) + 1)
                pcs[r.stop] = pc
                rows.append(r._replace(blank=r.blank + blank, submit=r.submit + done, wait=wait))
        self.assertEqual(len(timing.check_stops(rows, pcs.get)), 9)
        with self.assertRaises(ValueError):
            timing.check_stops(rows[:-1], pcs.get)
        with self.assertRaises(ValueError):
            timing.check_stops([rows[0]._replace(wait=1), *rows[1:]], pcs.get)
        pcs[3], pcs[4] = pcs[4], pcs[3]
        with self.assertRaises(ValueError):
            timing.check_stops(rows, pcs.get)
