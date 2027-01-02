#!/usr/bin/env python3
"""Consistency checks of the recovered scene boundaries against the local
PCSX2 captures copied under analysis/scene-*/paused.json.

Every number here is read from a capture; nothing is re-sampled from the ISO.
The guest words are executed where a listing exists (leaf pre-filter).

Usage: python3 -I scripts/check_scene_captures.py [analysis-dir] > report
"""
import json
import math
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ANALYSIS = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "analysis"
sys.path.insert(0, str(ROOT / "scripts"))
from ee_ref_scene import EE, bits, listing  # noqa: E402


def f(u):
    return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]


def single(x):
    return f(bits(x))


def check(label, ok, detail=""):
    print(f"{'PASS' if ok else 'FAIL'} {label}{': ' + detail if detail else ''}")
    return 0 if ok else 1


def query_capture(path):
    d = json.loads(Path(path).read_text())
    return d["query_frames"][0]


def leaf_scan(root_words, table_words, start, end):
    """Execute 002ACCC0..002ACD34 through the 002ACA90 words on a leaf table."""
    ee = EE(listing(ANALYSIS / "scene-candidate-2aca90.txt"))
    NODE, TAB, SEG = 0x1000, 0x2000, 0x3000
    ee.wr(NODE + 0x18, 4, 0); ee.wr(NODE + 0x1C, 4, TAB)
    for i, w in enumerate(table_words):
        ee.wr(TAB + 4 * i, 4, w)
    for i in range(3):
        ee.putf(SEG + 4 + 4 * i, start[i]); ee.putf(SEG + 0x10 + 4 * i, end[i])
    ee.set("s1", NODE); ee.set("s5", SEG); ee.set("t0", 0); ee.set("sp", 0xF000); ee.set("s4", 0xE000); ee.set("s3", 0xE400)
    ee.hooks[0x2ACA48] = lambda e: e.r("ra")
    pc, npc = 0x2ACC7C, 0x2ACC80   # full setup: node +18/+1C reads and register roles
    for _ in range(200):
        if pc == 0x2ACE34:
            return "skipped"
        if pc >= 0x2ACD44:          # face loop reached: the table was scanned
            return "scanned"
        taken, target, likely = ee.exec_one(pc, ee.words[pc]); after = npc + 4
        if taken:
            ee.exec_one(npc, ee.words[npc])
            pc, npc = target & 0xFFFFFFFF, (target & 0xFFFFFFFF) + 4
        elif likely:
            pc, npc = after, after + 4
        else:
            pc, npc = npc, after
    return "skipped"


def main():
    failures = 0
    print("# Capture consistency checks")
    for name in ("scene-lnmoaziq", "scene-i6hbb8nu"):
        q = query_capture(ANALYSIS / name / "paused.json")
        print(f"\n## {name} (stop {q['requested_pc']:#x}, candidate {q['candidate']:#x}, root {q['root']:#x})")
        start, end = [f(w) for w in q["local"][1:4]], [f(w) for w in q["local"][4:7]]
        print(f"local start {start}\nlocal end   {end}")
        segment_finite = all(math.isfinite(v) for v in start + end)
        failures += check("captured local segment coordinates are finite", segment_finite)
        same = q["world"] == q["local"]
        failures += check("world and local segment words are identical in this capture", same)
        # (a) child-index rule along the host-predicted start path
        path_bounds_finite = all(
            math.isfinite(f(w)) for node in q["start_path"] for w in node[1:7]
        )
        failures += check("start-path bounds are finite", path_bounds_finite)
        transitions = 0
        ok_all = True
        for a, b in zip(q["start_path"], q["start_path"][1:]):
            bounds = [f(w) for w in a[1:7]]
            children = a[7]
            index = 0
            for i in range(3):
                mid = single(single(bounds[i] + bounds[i + 3]) * 0.5)
                delta = single(mid - start[i])
                index |= (1 if delta < 0 or (delta == 0 and str(delta)[0] == "-") else 0) << i
            ok_all &= (children + 32 * index) == b[0]
            transitions += 1
        last = q["start_path"][-1]
        failures += check(f"start path: {transitions} transitions each equal child_base + 32*index (midpoint sign, x/y/z bits)",
                          ok_all and transitions >= 4)
        failures += check("start path ends in a leaf (node+18 == 0)", last[7] == 0)
        inside = all(f(last[1 + i]) <= start[i] <= f(last[4 + i]) for i in range(3))
        failures += check("start point lies inside the start leaf bounds (inclusive)", inside)
        # (b) accepted leaf table (the older sampler build did not record it)
        leaf = q["leaf_words"]
        failures += check("accepted node +18 is zero", leaf[6] == 0)
        if "leaf_table_words" in q:
            table = q["leaf_table_words"]
            count = table[6] & 0xFFFF
            failures += check("accepted node +1C equals the sampled table pointer", leaf[7] == q["leaf_table"])
            failures += check(f"table +18 holds a 16-bit count ({count}) matching the sampled indices", count == len(q["leaf_indices"]) == q["leaf_index_sample_count"])
            lower, upper = [f(w) for w in table[0:3]], [f(w) for w in table[3:6]]
            print(f"table bounds lower {lower} upper {upper}")
            bounds_finite = all(math.isfinite(v) for v in lower + upper)
            bounds_ordered = all(l <= u for l, u in zip(lower, upper))
            failures += check("table bounds are finite and ordered", bounds_finite and bounds_ordered)
            packed = []
            if len(table) > 6:
                packed.append((table[6] >> 16) & 0xFFFF)
                for word in table[7:]:
                    packed.extend((word & 0xFFFF, (word >> 16) & 0xFFFF))
            packed = packed[:count]
            sampled_indices = q["leaf_indices"]
            failures += check(
                f"captured packed table indices match the sampled prefix ({len(packed)} words)",
                len(sampled_indices) >= len(packed) and packed == sampled_indices[:len(packed)],
            )
            failures += check("accepted face index is the first packed index", q["leaf_indices"][0] == q["last_index"])
            result = leaf_scan(q["root_words"], table, start, end)
            failures += check("guest words scan this table for the captured segment (002ACCC0..002ACD34)", result == "scanned", result)
            seg_hits = segment_finite and bounds_finite and all(
                not (start[i] < lower[i] and end[i] < lower[i])
                and not (start[i] > upper[i] and end[i] > upper[i])
                for i in range(3)
            )
            failures += check("captured segment straddles or touches every table axis (strict-outside rule)", seg_hits)
        # (c) face halfwords at receiver+6C + index*32
        fw = q["face_words"]
        hw = [(fw[4] >> (16 * (k % 2))) & 0xFFFF for k in range(2)] + [(fw[5] >> (16 * (k % 2))) & 0xFFFF for k in range(2)]
        print(f"face {q['last_index']} halfwords +10/+12/+14/+16 = {hw}")
        failures += check("face halfwords are below the candidate count", all(h < q["count"] for h in hw[:3]))
        print("note: the fourth halfword is " + ("zero" if hw[3] == 0 else "nonzero") + "; the retry condition at 001A285C is not in the bundle")
        # (d) the accepted leaf differs from the start leaf: the walk used the slab search
        print(f"note: start leaf {last[0]:#x} differs from the accepted leaf {q['last_leaf']:#x}")
    print("\n## 002B1D88 entry captures")
    for name in ("scene-stack-a", "scene-stack-b"):
        d = json.loads((ANALYSIS / name / "paused.json").read_text())
        stacks = d["traversal_stacks"]
        frame = stacks["01F7F5A0"]          # 002ACA90 frame, sp = 01F7F550
        w = frame["words"]
        delta = w[0:3]; recip = w[4:7]; a_block = w[8:11]; start_block = w[12:15]
        print(f"\n## {name}")
        print(f"sp+00 delta  {[f(x) for x in delta]}")
        print(f"sp+10 1/delta {[f(x) for x in recip]}")
        print(f"sp+20 point   {[f(x) for x in a_block]}")
        print(f"sp+30 start   {[f(x) for x in start_block]}")
        one = 1.0
        rec_ok = all(single(single(1.0) / single(f(d)) ) == single(f(r)) or single(1.0 / f(d)) == f(r) for d, r in zip(delta, recip))
        failures += check("sp+10 holds the single-precision reciprocals of sp+00", rec_ok)
        failures += check("sp+30 (s5+04..) equals sp+20 (inside-start path copied the start point)", a_block == start_block)
        print("note: the sampler kept sp+00..sp+7C of the 002ACA90 frame only; its previous-node, status and saved-index words were not captured")
        failures += check("saved s2 at sp+D0 is the manager 00DCD0B0 and ra at sp+108 is 002BF52C",
                          stacks["01F7F670"]["words"][0] == 0x00DCD0B0 and stacks["01F7F670"]["words"][14] == 0x002BF52C)
    print(f"\nfailures {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
