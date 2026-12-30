"""Check recorded traversal stack words from two local paused captures.

Assumptions: the relevant pre-prologue SP is 0x01F7F550, the JSON words
are 32-bit little-endian values, and the caller's +0x84/+0x88 slots use that
same SP. This checks captured data only; the stops are separate, not a trace.
"""
import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SP = 0x01F7F550

# Argument XYZ words at SP+0/+4/+8, SP+16/+20/+24, and SP+32/+36/+40.
EXPECTED = {
    "scene-svn0iguf": (
        (3227189048, 1059268909, 3219415520),
        (3197477038, 1070126367, 3205462668),
        (1098907648, 1060956685, 3247754445),
    ),
    "scene-gbjcu5hm": (
        (3227189048, 1059268909, 3219415520),
        (3197477038, 1070126367, 3205462668),
        (1098907648, 1060956779, 3247754445),
    ),
}
EXPECTED_CALLER_WORDS = (0x011BD7FC, 0)


def f32(word):
    return struct.unpack("<f", struct.pack("<I", word))[0]


def window_at(capture, helper_sp):
    # pcsx2_scene.py:399-408 keys each stack window by helper_sp + 0x50.
    key = f"{helper_sp + 0x50:08X}"
    window = capture["traversal_stacks"][key]
    assert window["helper_sp"] == helper_sp, f"{key}: wrong helper_sp"
    return window["words"]


def word_at(capture, address):
    # The 32-word helper windows overlap; locate the captured word by address.
    for window in capture["traversal_stacks"].values():
        offset = address - window["helper_sp"]
        if 0 <= offset < 32 * 4 and offset % 4 == 0:
            return window["words"][offset // 4]
    raise AssertionError(f"no captured helper window covers 0x{address:08X}")


def check(name, expected_xyz):
    path = ROOT / "analysis" / name / "paused.json"
    capture = json.loads(path.read_text(encoding="utf-8"))

    # The window keyed 01F7F5A0 begins at assumed SP 01F7F550.
    words = window_at(capture, SP)
    xyz_words = (tuple(words[0:3]), tuple(words[4:7]), tuple(words[8:11]))
    assert xyz_words == expected_xyz, (
        f"{name}: argument XYZ words differ: {xyz_words!r}"
    )
    xyz = tuple(tuple(f32(word) for word in block) for block in xyz_words)
    assert all(math.isfinite(component) for block in xyz for component in block)

    # SP+0x84/+0x88 are 01F7F5D4/D8; these land at indices 9/10 in
    # pcsx2_scene.py's helper_sp=01F7F5B0 window (key 01F7F600).
    caller_words = tuple(word_at(capture, SP + offset) for offset in (0x84, 0x88))
    assert caller_words == EXPECTED_CALLER_WORDS, (
        f"{name}: caller +0x84/+0x88 words are "
        f"{caller_words[0]:08X}, {caller_words[1]:08X}"
    )
    print(f"{name}: XYZ={xyz}; caller +0x84/+0x88="
          f"{caller_words[0]:08X}, {caller_words[1]:08X}")


def main():
    for name, expected_xyz in EXPECTED.items():
        check(name, expected_xyz)
    print("PASS: captured stack words match the stated SP/window assumptions.")


if __name__ == "__main__":
    main()
