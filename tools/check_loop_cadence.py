#!/usr/bin/env python3
"""Replay the private PCSX2 NTSC timing observation offline. Never launch a VM."""

import csv
import hashlib
import math
from pathlib import Path
import struct
from typing import NamedTuple


ROOT = Path(__file__).resolve().parents[1] / "analysis"
CAPTURE = ROOT / "cadence-o2q6yicr"
EE_HZ = 294_912_000
LOOP, VBLANK, RELOAD, SUBMIT = 0x1005C8, 0x3B931C, 0x3BA950, 0x3BB278

# Visually identified highlighted PC cells in the four debugger views.
# Match pixels, not filenames or the expected order of the breakpoints.
PC_CELLS = {
    "264999c107d97517a7cfb6be393afa50c970496f2fa67a26885ab2fa85a45ade": VBLANK,
    "b7a9d5e70cf0f676f13e919cd2f6acb4129c6955bd19f3f8c5b1780ef7d2393a": RELOAD,
    "003a695d8f3cc72df195115ac71c47fcfa9f3ec804804dc0a95bbafd65a9cf7f": SUBMIT,
    "3249ca4b2cc87e031f0df23978588357769a8a2fcab7ad2766c1912ddfcd5f5f": LOOP,
}
GS_MODE = "a8271112be758856dfe43f89d16c5f3fa35de2550d99d8282f1060dd1490d5bc"


class Sample(NamedTuple):
    stop: int
    clock: int
    blank: int
    submit: int
    wait: int
    request: int
    mode: int
    count: int
    registered: int
    manager: int
    context: int
    raw: int


def read_pc(stop):
    from PIL import Image

    with Image.open(CAPTURE / f"stop-{stop}.png") as image:
        def digest(box):
            return hashlib.sha256(image.crop(box).convert("RGB").tobytes()).hexdigest()

        pc = PC_CELLS.get(digest((1060, 255, 1140, 273)))
        if not pc or digest((5, 57, 240, 249)) != GS_MODE:
            raise ValueError(f"unrecognized PC or GS mode at stop {stop}")
        return pc


def seconds_between(a, b):
    # CP0 Count wraps once in the unpaused window. The game's raw delta
    # samples Count slightly before it refreshes the baseline at 0025F9F8.
    elapsed = ((b.count - a.count) & 0xFFFFFFFF) / EE_HZ
    raw, = struct.unpack("<f", struct.pack("<I", b.raw))
    if b.clock != a.clock + 1 or not 0 < elapsed < 0.1 or not math.isclose(
            raw, elapsed, abs_tol=0.000001):
        raise ValueError(f"inconsistent EE timing at clock {b.clock}")
    return elapsed


def check_stops(rows, pc_at):
    if len(rows) != 50:
        raise ValueError("expected 50 frozen observations")
    calls = []
    for i in range(0, len(rows), 5):
        group = rows[i:i+5]
        if [r.stop for r in group] != list(range(i+1, i+6)):
            raise ValueError("missing or reordered stop")
        if [pc_at(r.stop) for r in group] != [VBLANK, VBLANK, RELOAD, SUBMIT, LOOP]:
            raise ValueError(f"unexpected event order near stop {i+1}")
        call = group[-1]
        # Both interrupt stops precede the decrement. RELOAD follows the store.
        for r, db, ds, wait in zip(group, (-1, 0, 0, 0, 0), (-1, -1, -1, 0, 0),
                                   (2, 1, 2, 2, 2)):
            if (r.clock, r.blank, r.submit, r.wait, r.count, r.raw) != (
                    3570 + i // 5, call.blank + db, call.submit + ds, wait, call.count, call.raw):
                raise ValueError(f"inconsistent field, submission or clock at stop {r.stop}")
        calls.append(call)
    for a, b in zip(calls, calls[1:]):
        if (b.blank - a.blank, b.submit - a.submit) != (2, 1):
            raise ValueError(f"loop cadence changed at stop {b.stop}")
    return [seconds_between(a, b) for a, b in zip(calls, calls[1:])]


def check_running(rows):
    # Asynchronous reads can land between the IRQ, submission and clock
    # increment. Compare matching endpoints; don't count poll rows as frames.
    if not rows or rows[0].clock != 3596 or rows[-1].clock != 3760:
        raise ValueError("incomplete unpaused window")
    first, last = rows[0], rows[-1]
    if (last.blank - first.blank, last.submit - first.submit) != (328, 164):
        raise ValueError("unpaused field/submission totals changed")
    intervals = []
    for a, b in zip(rows, rows[1:]):
        if a.stop or b.stop or not 0 <= b.blank - a.blank <= 2 or not 0 <= b.submit - a.submit <= 1:
            raise ValueError("pause or counter discontinuity")
        if a.clock != b.clock:
            intervals.append(seconds_between(a, b))
        elif (a.count, a.raw) != (b.count, b.raw):
            raise ValueError("inconsistent duplicate clock")
    return intervals


def main():
    if hashlib.sha256((ROOT / "stage2.bin").read_bytes()).hexdigest() != (
            "d1756feca6c1c4574afc28b40a718ef68963c40a8b2ad019e880bc8f4abcfc91"):
        raise ValueError("unexpected USA image")
    log = (CAPTURE / "PCSX2/logs/emulog.txt").read_text(encoding="utf-8")
    if not all(s in log for s in ("PCSX2 v2.8.2", "Serial: SLUS-20500", "CRC: E169BAF8",
                                  "UpdateVSyncRate: Mode Changed to NTSC.")):
        raise ValueError("unexpected VM, disc or video mode")
    with (CAPTURE / "cadence.csv").open(newline="", encoding="ascii") as f:
        reader = csv.reader(f, strict=True)
        if tuple(next(reader, [])) != Sample._fields:
            raise ValueError("unexpected timing columns")
        rows = [Sample(*map(int, row)) for row in reader]
    stopped = [r for r in rows if r.stop]
    running = [r for r in rows if r.clock >= 3596]
    for r in stopped + running:
        if (any(not 0 <= x <= 0xFFFFFFFF for x in r) or
                (r.context, r.registered, r.manager, r.request, r.mode) !=
                (0x505430, 48, 0xDCD0B0, 2, 2)):
            raise ValueError(f"unexpected scene or timing configuration at clock {r.clock}")
    traced = check_stops(stopped, read_pc)
    free = check_running(running)
    print(f"PASS {len(traced)} complete loop intervals: two VBlanks and one submission each")
    print(f"PASS {len(free)} unpaused clock intervals, 328 fields, 164 submissions; "
          f"mean {1000*sum(free)/len(free):.4f} ms, {len(free)/sum(free):.3f} Hz (EE time)")


if __name__ == "__main__":
    main()
