#!/usr/bin/env python3
"""Check the EE clock's one-shot override before finish_clock."""

from pathlib import Path
from struct import pack, unpack, unpack_from


BASE = 0x100000
IMAGE = Path(__file__).resolve().parents[1] / "analysis" / "stage2.bin"
OVERRIDE = 0x4F7E14
BUSY = 0x4F7E18
NOMINAL = 0x4F7E00
RATE = 0x4F7DFC
ACCUMULATED = 0x79EF68
SCALED = 0x4F7DF4
SELECTED = 0x4F7DF0
PUBLISHED = 0x4F7E24

# Address-pinned lift below: check every word in the gate and override
# blocks, including the branch delay slots, against the local image.
WORDS = (
    (0x25FA54, "3C03004F 90627E14 14400033 0060302D"),
    (0x25FB2C, "3C03007A 3C02004F C460EF68 8E047E18 46140000 E4547DF4 "
               "14800011 E460EF68"),
    (0x25FB4C, "3C02004F 44800000 C4417E00 3C03004F 24657DF0 46000832 "
               "00000000 45000006 0060202D"),
    (0x25FB70, "3C02004F 3C013F80 44810800 C4407DFC 46000843 10000006 "
               "E4A10000"),
    (0x25FB8C, "3C02004F 3C03004F C4407E00 0060202D E4607DF0"),
    (0x25FBA0, "C4807DF0 A0C07E14 E6407E24"),
)


def verify_words(image):
    for start, words in WORDS:
        for index, word in enumerate(words.split()):
            address = start + 4 * index
            actual, = unpack_from("<I", image, address - BASE)
            if actual != int(word, 16):
                raise ValueError(f"{address:08X}: expected {word}, got {actual:08X}")


def float_bits(value):
    return unpack("<I", pack("<f", value))[0]


def as_float(bits):
    return unpack("<f", pack("<I", bits))[0]


def override_writes(cells, scaled_bits):
    """Lift only the checked blocks; inputs are sparse EE cells and f20 bits."""
    if not cells[OVERRIDE]:  # 25FA5C falls through to the ordinary path.
        return []

    accumulated = float_bits(as_float(cells[ACCUMULATED]) + as_float(scaled_bits))
    # 25FB48 still commits the sum when the branch at 25FB44 is taken.
    writes = [(SCALED, scaled_bits), (ACCUMULATED, accumulated)]
    selected = cells[NOMINAL]
    if not cells[BUSY] and as_float(selected) == 0.0:
        # 25FB68 falls through to 25FB80, and 25FB88 stores its result.
        selected = float_bits(1.0 / as_float(cells[RATE]))
    # A nonzero nominal value skips the divide. Busy jumps to 25FB8C and
    # stores nominal directly, even when nominal is zero.
    writes.extend(((SELECTED, selected), (OVERRIDE, 0), (PUBLISHED, selected)))
    return writes


def main(invoke=None):
    verify_words(IMAGE.read_bytes())
    cases = (
        ("clear flag falls through", 0, {}, None),
        ("unbusy, nonzero nominal", 1, {BUSY: 0, NOMINAL: 0x3D800000}, 0x3D800000),
        ("unbusy, zero nominal", 0x80, {BUSY: 0, NOMINAL: 0, RATE: float_bits(32)}, 0x3D000000),
        ("unbusy, negative zero", 1,
         {BUSY: 0, NOMINAL: 0x80000000, RATE: float_bits(64)}, 0x3C800000),
        ("busy, zero nominal", 1, {BUSY: 1, NOMINAL: 0}, 0),
        ("busy, negative zero", 1, {BUSY: 1, NOMINAL: 0x80000000}, 0x80000000),
        ("busy, nonzero nominal", 1, {BUSY: 0x80000000, NOMINAL: 0x3E000000}, 0x3E000000),
    )
    consumed = 0
    for name, flag, inputs, selected in cases:
        cells = {OVERRIDE: flag, **inputs}
        expected = []
        if selected is not None:
            cells[ACCUMULATED] = 0x3E800000  # 0.25
            expected = [(SCALED, 0x3E000000), (ACCUMULATED, 0x3EC00000),
                        (SELECTED, selected), (OVERRIDE, 0), (PUBLISHED, selected)]
        writes = override_writes(cells, 0x3E000000)  # f20 = 0.125
        if writes != expected:
            raise AssertionError(f"{name}: expected writes {expected!r}, got {writes!r}")
        if invoke:
            data=[flag,inputs.get(BUSY,0),inputs.get(NOMINAL,0),inputs.get(RATE,0),
                  0x3e800000,0,0]
            status,actual=invoke("probe_clock",pack("<7I",*data),pack("<f",0.125))
            if writes:
                data[0]=0
                data[4:]=[0x3ec00000,0x3e000000,selected]
            if status!=bool(writes) or actual[0].raw!=pack("<7I",*data):
                raise AssertionError(f"Native clock override: {name}")
            status,again=invoke("probe_clock",actual[0].raw,pack("<f",0.25))
            if status!=0 or again[0].raw!=actual[0].raw:
                raise AssertionError(f"Repeated clock override: {name}")
        if writes:
            cells.update(writes)
            if override_writes(cells, 0x3E800000):
                raise AssertionError(f"{name}: consumed flag re-entered the override")
            consumed += 1

    if invoke:
        for bad in ((1,0,0,0,0),(1,0,0,0x7f800000,0),(1,1,0x7fc00000,0,0),
                    (1,1,0,0,0x7f800000),(256,0,0,0,0)):
            packet=pack("<7I",*bad,0,0)
            status,actual=invoke("probe_clock",packet,pack("<f",0.125))
            if status!=-1 or actual[0].raw!=packet:
                raise AssertionError("Invalid clock override committed")
        print("PASS Windows/ARM64 override selection, consumption and five atomic errors")
    print(f"PASS {len(cases)} EE clock override cases and {consumed} flag-consumption rechecks "
          "(0x0025FA54 gate, 0x0025FB2C-0x0025FBA8 override)")


if __name__ == "__main__":
    main()
