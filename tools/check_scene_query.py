"""Differential check for scene_query against the 002BF168 listing.

Runs the real instruction words from analysis/query.txt (002BF168..002BF5E0)
in a small interpreter, hooking only the call sites whose bodies are not
recovered, then runs the same scenario through the native scene_query via
``scene_query_test --differential`` and compares the result lines.

Usage: py -3 -B tools/check_scene_query.py [path\\to\\query.txt] [test.exe]
Nothing here needs the ISO or the stage 2 image.
"""
import math
import random
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LISTING = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "analysis" / "query.txt"
TEST = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "analysis" / "scene-query-test.exe"
RAM = 0x10000
MANAGER, TABLE, OUT, PARENT, RECEIVER = 0x1000, 0x1100, 0x2000, 0x3000, 0x3200
OBJECTS = [0x4000 + 0x100 * i for i in range(6)]
RETURN = 0xFFFFF0
MASK = (1 << 64) - 1


def f32(x):
    try:
        return struct.unpack("<f", struct.pack("<f", x))[0]
    except OverflowError:
        return math.copysign(math.inf, x)


def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def value(x):
    return struct.unpack("<f", struct.pack("<I", x & 0xFFFFFFFF))[0]


class Memory:
    def __init__(self):
        self.ram = bytearray(RAM)
        self.written = {}

    def read(self, p, n):
        if p < 0 or p + n > RAM:
            raise ValueError(f"read {p:x}")
        return int.from_bytes(self.ram[p:p + n], "little")

    def write(self, p, n, v):
        if p < 0 or p + n > RAM:
            raise ValueError(f"write {p:x}")
        self.ram[p:p + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, "little")
        if n == 4:
            self.written[p] = v & 0xFFFFFFFF


class Scenario:
    """Shared service models. scene_query_test.c mirrors these exactly."""

    def __init__(self):
        self.mem = Memory()
        self.list_mask = [0] * 4
        self.count = [0] * 4
        self.object = [[0] * 16 for _ in range(4)]
        self.steps = []
        self.broadphase = 1
        self.narrow = []
        self.frames = []
        self.notify = []


def run(sc, start, end, mask):
    mem = sc.mem
    r = [0] * 32
    f = [0.0] * 32
    acc = 0.0
    cond = False
    r[29], r[31] = 0x7F00, RETURN
    r[4], r[5], r[6], r[10] = MANAGER, 0x2100, OUT, mask  # a0, a1, a2, t2
    for i in range(3):
        mem.write(0x2100 + 4 + 4 * i, 4, bits(start[i]))
        mem.write(0x2100 + 16 + 4 * i, 4, bits(end[i]))
    words = {}
    for line in LISTING.read_text(encoding="utf-8-sig").splitlines():
        if len(line) > 9 and line[8] == ":":
            words[int(line[:8], 16)] = int(line[10:18], 16)

    def step_narrow():
        a1, a2, limit = r[5], r[6], f[12]
        sc.narrow.append(bits(limit))
        # The object-frame segment the receiver sees: word, start, end at a1.
        sc.frames.append([mem.read(a1 + 4 + 4 * i, 4) for i in range(6)])
        mem.write(a2 + 0x1C, 4, bits(limit))  # 002ACAE0
        accept, frac = sc.steps[len(sc.narrow) - 1] if len(sc.narrow) <= len(sc.steps) else (0, 0)
        t = value(frac)
        if not accept or limit < t:  # 001A28A4: limit < t rejects
            return 0
        mem.write(a2 + 0x1C, 4, frac)
        return 1

    def service(pc):
        """Bodies not recovered; the models match scene_query_test.c."""
        r[31] = pc + 8
        r[2] = 0
        if pc == 0x2BF2A4:  # 002B82D8, from query-manager.txt
            for off in (0x4e, 0x3e, 0x2c, 0x18):
                mem.write(r[4] + off, 2, 0)
        elif pc == 0x2BF2F0:
            r[2] = sc.broadphase
        elif pc == 0x2BF310:
            r[2] = sc.list_mask[r[19]]
        elif pc == 0x2BF330:
            r[2] = sc.count[r[19]]
        elif pc == 0x2BF364:
            r[2] = sc.object[r[19]][r[17]]
        elif pc == 0x2BF524:
            r[2] = step_narrow()
        elif pc == 0x2BF538:  # 00472A70(out, result, object); a1 is s4 until the delay slot
            mem.write(r[4], 4, r[6])
            mem.write(r[4] + 0x1C, 4, mem.read(r[20] + 0x1C, 4))
        elif pc == 0x2BF554:
            sc.notify.append((r[19], r[17]))
        # 0x2BF2D0 (+110), 0x2BF590 (004728C0) and 0x2BF5A0 (+B8) are empty.

    hooks = {0x2BF2A4, 0x2BF2D0, 0x2BF2F0, 0x2BF310, 0x2BF330, 0x2BF364,
             0x2BF524, 0x2BF538, 0x2BF554, 0x2BF590, 0x2BF5A0}
    signed = lambda x: x - (1 << 64) if x >> 63 else x
    pc, nxt = 0x2BF168, 0x2BF16C
    for _ in range(200000):
        if pc == RETURN:
            break
        if pc in hooks:
            service(pc)
            pc, nxt = nxt, nxt + 4
            continue
        w = words[pc]
        op = w >> 26
        rs, rt, rd = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        imm = w & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        jump = None
        if op == 0:
            fn = w & 63
            if fn == 0x00:  # nop
                pass
            elif fn == 0x2D:  # daddu
                r[rd] = (r[rs] + r[rt]) & MASK
            elif fn == 0x24:
                r[rd] = r[rs] & r[rt]
            elif fn == 0x2A:
                r[rd] = int(signed(r[rs]) < signed(r[rt]))
            elif fn == 0x2B:
                r[rd] = int(r[rs] < r[rt])
            elif fn == 8:
                jump = r[rs]
            else:
                raise ValueError(f"special {fn:02x} at {pc:08X}")
        elif op in (2, 3):
            jump = ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
            if op == 3:
                r[31] = pc + 8
        elif op in (4, 5, 6):
            taken = {4: r[rs] == r[rt], 5: r[rs] != r[rt], 6: signed(r[rs]) <= 0}[op]
            if taken:
                jump = nxt + 4 * simm
        elif op in (8, 9):
            r[rt] = (r[rs] + simm) & MASK
        elif op == 10:
            r[rt] = int(signed(r[rs]) < simm)
        elif op == 11:
            r[rt] = int(r[rs] < (simm & MASK))
        elif op == 12:
            r[rt] = r[rs] & imm
        elif op == 13:
            r[rt] = r[rs] | imm
        elif op == 14:
            r[rt] = r[rs] ^ imm
        elif op == 15:
            r[rt] = imm << 16
        elif op == 17:
            fmt, fs, fd = rs, (w >> 11) & 31, (w >> 6) & 31
            ft = rt
            fn = w & 63
            if fmt == 0:
                r[rt] = bits(f[fs])
            elif fmt == 4:
                f[fs] = value(r[rt])
            elif fmt == 8:
                taken = ((rt & 1) == 1) == cond
                if taken:
                    jump = nxt + 4 * imm
                elif rt & 2:  # branch-likely: skip the delay slot
                    nxt += 4
            elif fmt == 16:
                if fn == 0x00: f[fd] = f32(f[fs] + f[ft])
                elif fn == 0x01: f[fd] = f32(f[fs] - f[ft])
                elif fn == 0x02: f[fd] = f32(f[fs] * f[ft])
                elif fn == 0x03: f[fd] = f32(f[fs] / f[ft])
                elif fn == 0x05: f[fd] = abs(f[fs])
                elif fn == 0x06: f[fd] = f[fs]
                elif fn == 0x32: cond = f[fs] == f[ft]
                elif fn == 0x34: cond = f[fs] < f[ft]
                elif fn == 0x36: cond = f[fs] <= f[ft]
                elif fn == 0x1A: acc = f32(f[fs] * f[ft])
                elif fn == 0x1C: f[fd] = f32(acc + f32(f[fs] * f[ft]))
                elif fn == 0x1E: acc = f32(acc + f32(f[fs] * f[ft]))
                else: raise ValueError(f"c1 {fn:02x} at {pc:08X}")
            else:
                raise ValueError(f"fmt {fmt} at {pc:08X}")
        elif op in (32, 33, 34, 35, 36, 37):
            p = (r[rs] + simm) & MASK
            n = {32: 1, 33: 2, 34: 2, 35: 4, 36: 1, 37: 2}[op]
            v = mem.read(p, n)
            if op in (32, 33) and v >> (8 * n - 1):
                v -= 1 << 8 * n
            r[rt] = v & MASK
        elif op in (40, 41, 43):
            mem.write((r[rs] + simm) & MASK, {40: 1, 41: 2, 43: 4}[op], r[rt])
        elif op == 49:
            f[rt] = value(mem.read((r[rs] + simm) & MASK, 4))
        elif op == 57:
            mem.write((r[rs] + simm) & MASK, 4, bits(f[rt]))
        elif op == 55:
            r[rt] = mem.read((r[rs] + simm) & MASK, 8)
        elif op == 63:
            mem.write((r[rs] + simm) & MASK, 8, r[rt])
        else:
            raise ValueError(f"op {op} at {pc:08X} {w:08X}")
        pc, nxt = nxt, nxt + 4
        if jump is not None:
            nxt = jump
    else:
        raise ValueError("instruction budget")
    return [1 if r[2] else 0, mem.read(OUT, 4), mem.read(OUT + 0x1C, 4), len(sc.narrow), len(sc.notify)]


def format_result(sc, res):
    text = f"{int(res[0])} {res[1]:x} {res[2]:x} {res[3]} {res[4]}"
    for a, b in sc.notify[:64]:
        text += f" {a:x}:{b:x}"
    for x, frame in zip(sc.narrow[:64], sc.frames[:64]):
        text += f" {x:x}" + "".join(f".{v:x}" for v in frame)
    return text


def build(seed):
    rng = random.Random(seed)
    sc = Scenario()
    mem = sc.mem
    mem.write(MANAGER + 0x84, 4, TABLE)
    for slot in (0x110, 0x10C, 0xB8):
        mem.write(TABLE + slot, 4, 0x2BF000 + slot)
    for a in OBJECTS:
        mem.write(a + 4, 4, PARENT)
        mem.write(PARENT + 12, 4, RECEIVER)
        for i in range(12):
            mem.write(a + 0x10 + 4 * i, 4, bits(rng.uniform(-2, 2)))
    for lst in range(4):
        sc.list_mask[lst] = rng.randint(0, 3)
        sc.count[lst] = rng.randint(0, 5)
        for i in range(sc.count[lst]):
            sc.object[lst][i] = rng.choice(OBJECTS)
    sc.broadphase = 1 if any(sc.count[l] for l in range(4)) else 0
    return sc


def line(name, sc, start, end, mask, budget):
    text = f"{name} {mask:x} " + " ".join(f"{bits(x):x}" for x in start + end) + f" {budget} "
    mem = " ".join(f"{p:x}:{v:x}" for p, v in sorted(sc.mem.written.items()))
    steps = " ".join(f"{a}:{t:x}" for a, t in sc.steps)
    lists = " ".join(f"{sc.list_mask[l]} {sc.count[l]} " + " ".join(f"{o:x}" for o in sc.object[l][:sc.count[l]])
                     for l in range(4))
    return text + f"{len(sc.mem.written)} {mem} {len(sc.steps)} {steps} {lists}"


def arm_probe():
    from check_assets_arm import (DATA, RETURN as stop, STACK, UC_ARCH_ARM64, UC_MODE_ARM,
                                  UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                                  UC_ARM64_REG_X0, Uc, check, load)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    entry = load(cpu, "libscene-probe.so")["probe_scene"]
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(DATA, RAM+0x3000, 3)
    cpu.mem_map(stop, 4096, 5)

    def invoke(name, sc, start, end, mask, budget):
        prefix = sc.list_mask + sc.count + sum(sc.object, [])
        steps = [v for pair in sc.steps for v in pair]
        script = struct.pack("<72I", *prefix) + struct.pack(f"<{len(steps)}I", *steps)
        script = script.ljust(800, b"\0") + struct.pack("<I", len(sc.steps))
        cpu.mem_write(DATA, bytes(sc.mem.ram))
        cpu.mem_write(DATA+RAM, script.ljust(4096, b"\0"))
        segment, out = DATA+RAM+4096, DATA+RAM+8192
        cpu.mem_write(segment, struct.pack("<6f", *start, *end))
        cpu.reg_write(UC_ARM64_REG_SP, STACK+0x10000)
        cpu.reg_write(UC_ARM64_REG_LR, stop)
        for i, arg in enumerate((DATA+RAM, DATA, segment, mask, budget, out)):
            cpu.reg_write(UC_ARM64_REG_X0+i, arg)
        cpu.emu_start(entry, stop, count=500000)
        check(cpu.reg_read(UC_ARM64_REG_PC)==stop and cpu.reg_read(UC_ARM64_REG_X0)==1,
              f"ARM probe failed: {name}")
        return cpu.mem_read(out, 581*4)
    return invoke


def main():
    probe = arm_probe()
    cases = []
    # Fixed: hit, miss, nearest 0.8/0.3/0.5, reverse order, rejection, empty mask.
    fixed = [
        ("hit", 1, 0x3F000000), ("miss", 0, 0x3F000000),
        ("nearest-a", 1, 0x3F4CCCCD), ("nearest-b", 1, 0x3E99999A), ("nearest-c", 1, 0x3F000000),
        ("reject-first", 0, 0x3F000000),
    ]
    for name, accept, frac in fixed:
        sc = build(0)
        sc.list_mask = [1, 0, 0, 0]
        sc.count = [3, 0, 0, 0] if name.startswith("nearest") or name == "reject-first" else [1, 0, 0, 0]
        sc.object[0][:3] = OBJECTS[:3]
        sc.steps = [(accept, frac)] if not name.startswith("nearest") else [
            (1, 0x3F4CCCCD), (1, 0x3E99999A), (1, 0x3F000000)]
        if name == "reject-first":
            sc.steps = [(0, 0x3F000000), (1, 0x3F000000)]
        if name == "nearest-b":
            sc.steps.reverse()
        if name == "nearest-c":
            sc.steps = sc.steps[1:] + sc.steps[:1]
        cases.append((name, sc, [0.0, 0.0, 0.0], [1.0, 1.0, 1.0], 0xF, 100))
    cases.append(("masked-off", build(0), [0.0] * 3, [1.0] * 3, 0x0, 100))
    # Equal fractions: the second candidate passes (limit < t is false) and wins.
    tie = build(0)
    tie.list_mask, tie.count, tie.object[0][:2] = [1, 0, 0, 0], [2, 0, 0, 0], OBJECTS[1:3]
    tie.steps = [(1, 0x3F000000), (1, 0x3F000000)]
    cases.append(("tie", tie, [0.5, -0.5, 2.0], [3.0, 4.0, -6.0], 0xF, 100))
    # 002BF220: strictly below 1e-5 snaps; equal does not. c.eq.s skips too.
    for name, dx in (("snap-below", 0x3727C5AB), ("snap-equal", 0x3727C5AC), ("snap-above", 0x3727C5AD)):
        sc = build(0)
        sc.list_mask, sc.count, sc.object[0][0] = [1, 0, 0, 0], [1, 0, 0, 0], OBJECTS[0]
        sc.steps = [(1, 0x3F000000)]
        cases.append((name, sc, [0.0, -2.0, 0.0], [value(dx), -2.0, 1.0], 0xF, 100))
    # Zero-length segment and a candidate whose hook never runs out of steps.
    zero = build(0)
    zero.list_mask, zero.count = [1, 0, 0, 0], [1, 0, 0, 0]
    zero.steps = [(1, 0)]
    cases.append(("zero-segment", zero, [3.0, -4.0, 5.0], [3.0, -4.0, 5.0], 0xF, 100))
    # 002BF1F4..2A0: end components within 1e-5 of start are replaced by start.
    snap = build(0)
    snap.list_mask, snap.count, snap.object[0][0] = [1, 0, 0, 0], [1, 0, 0, 0], OBJECTS[0]
    snap.steps = [(1, 0x3F000000)]
    cases.append(("snap", snap, [1.0, 2.0, 3.0], [1.000001, 7.0, 8.0], 0xF, 100))
    for seed in range(48):
        sc = build(seed + 1)
        rng = random.Random(seed + 100)
        start = [f32(rng.uniform(-5, 5)) for _ in range(3)]
        end = [f32(rng.uniform(-5, 5)) for _ in range(3)]
        if seed % 7 == 0:  # tiny components exercise the 002BF1F4..2A0 snap
            end = [f32(start[i] + value(rng.choice([0, 0x3727C5A0, 0x3727C5AB, 0x3727C5AC, 0x3727C5AD, 0x38800000])))
                   for i in range(3)]
        sc.steps = [(rng.randint(0, 1), rng.choice([0, 0x3E800000, 0x3E99999A, 0x3F000000,
                                                     0x3F400000, 0x3F800000, 0x3F000001]))
                    for _ in range(24)]
        cases.append((f"random{seed}", sc, start, end, rng.randint(0, 15), 100))
    lines, expected = [], []
    for name, sc, start, end, mask, budget in cases:
        lines.append(line(name, sc, start, end, mask, budget))
        arm = probe(name, sc, start, end, mask, budget)
        res = run(sc, start, end, mask)
        expected.append(format_result(sc, res))
        words = res + [v for pair in sc.notify for v in pair]
        for limit, frame in zip(sc.narrow, sc.frames):
            words.extend([limit, *frame])
        if arm[:4*len(words)] != struct.pack(f"<{len(words)}I", *words):
            raise ValueError(f"ARM mismatch: {name}")
    proc = subprocess.run([str(TEST), "--differential"], input="\n".join(lines) + "\n",
                          capture_output=True, text=True, check=True)
    actual = proc.stdout.splitlines()
    if len(actual) != len(expected):
        raise ValueError(f"native produced {len(actual)} lines for {len(expected)} scenarios")
    bad = 0
    for (name, *_), e, a in zip(cases, expected, actual):
        if e != a:
            bad += 1
            print(f"MISMATCH {name}\n  MIPS   {e}\n  native {a}")
    if bad:
        raise SystemExit(f"{bad} of {len(cases)} scenarios differ")
    print(f"PASS Windows and emulated ARM64: {len(cases)} scene queries matched 002BF168")


if __name__ == "__main__":
    main()
