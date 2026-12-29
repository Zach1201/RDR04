#!/usr/bin/env python3
"""Narrow EE interpreter for the 0014D6E0 / 0014D8C0 listings.

Executes the real instruction words from analysis/scene-helper-14d6e0.txt so the
C translation in native/geometry.c is checked against the guest code rather than
a hand reading.  Only the instruction subset used by these two functions is
implemented.  Semantics follow the VU0 macro definitions: ADD/SUB/MUL write ACC
as well, ADDA overwrites ACC, MADD = ACC + fs*ft.bc, OPMSUB subtracts the cross
terms from ACC, DIV writes Q.  EE GPRs are 128 bits for quadword/MMI ops.

Usage: python3 -I ee_ref_14d6e0.py <listing> <out.json> [count] [seed]
"""
import json
import random
import re
import struct
import sys

MASK64 = (1 << 64) - 1
REG = {"zero": 0, "at": 1, "v0": 2, "v1": 3, "a0": 4, "a1": 5, "a2": 6, "a3": 7,
       "t0": 8, "t1": 9, "t2": 10, "t3": 11, "t4": 12, "t5": 13, "t6": 14, "t7": 15,
       "s0": 16, "s1": 17, "s2": 18, "s3": 19, "s4": 20, "s5": 21, "s6": 22, "s7": 23,
       "t8": 24, "t9": 25, "k0": 26, "k1": 27, "gp": 28, "sp": 29, "s8": 30, "ra": 31}
MAX_F = 3.4028234663852886e38
RET = 0xDEADBEE0


def f32(x):
    try:
        return struct.unpack("<f", struct.pack("<f", x))[0]
    except (OverflowError, ValueError):
        return float("inf") if x > 0 else float("-inf")


def bits(x):
    x = f32(x)
    if x != x:
        return 0x7FC00000
    if x == float("inf"):
        return 0x7F800000
    if x == float("-inf"):
        return 0xFF800000
    return struct.unpack("<I", struct.pack("<f", x))[0]


def frombits(u):
    return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]


def mac(r):
    """VU MAC result: single precision, overflow saturates to +-MAX_F, NaN keeps sign."""
    if r != r:
        return frombits(0x7FC00000 | (0x80000000 if str(r)[0] == "-" else 0))
    if r > MAX_F:
        return frombits(0x7F7FFFFF)
    if r < -MAX_F:
        return frombits(0xFF7FFFFF)
    return f32(r)


def sdiv(a, b):
    """FPU div.s in single precision (IEEE, no saturation)."""
    if b == 0.0:
        if a == 0.0 or a != a:
            return frombits(0x7FC00000)
        return float("inf") if (a > 0) == (not (bits(b) & 0x80000000)) else float("-inf")
    return f32(a / b)


def vudiv(a, b):
    """VDIV: Q = a/b with the VU zero-divisor rules (signed MAX_F)."""
    if b == 0.0:
        sign = (bits(a) ^ bits(b)) & 0x80000000
        return frombits(sign | 0x7F7FFFFF)
    r = f32(a / b)
    return mac(r)


class EE:
    def __init__(self, words):
        self.words = words
        self.mem = {}
        self.gpr = [0] * 32
        self.fpr = [0] * 32
        self.vf = [[0.0] * 4 for _ in range(32)]
        self.vf[0] = [0.0, 0.0, 0.0, 1.0]  # VF0 = (0, 0, 0, 1.0)
        self.acc = [0.0] * 4
        self.q = 0.0
        self.sa = 0
        self.pc = None

    def rd(self, a, n):
        return int.from_bytes(bytes(self.mem.get((a + i) & 0xFFFFFFFF, 0) for i in range(n)), "little")

    def wr(self, a, n, v):
        for i in range(n):
            self.mem[(a + i) & 0xFFFFFFFF] = (v >> (8 * i)) & 0xFF

    def putf(self, a, x):
        self.wr(a, 4, bits(x))

    def getf(self, a):
        return frombits(self.rd(a, 4))

    def execute(self, pc):
        """Run one instruction.  Returns (taken, target) for branches, else None."""
        w = self.words[pc]
        opn = w >> 26
        rs, rt, rd, sa, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        imm = w & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        g = self.gpr
        if opn == 0x00:
            if fn == 0x2D:
                g[rd] = (g[rs] + g[rt]) & MASK64
            elif fn == 0x24:
                g[rd] = g[rs] & g[rt]
            elif fn == 0x26:
                g[rd] = g[rs] ^ g[rt]
            elif fn == 0x02:  # srl (32-bit)
                g[rd] = (g[rt] & 0xFFFFFFFF) >> sa
            elif fn == 0x3A:  # dsrl
                g[rd] = g[rt] >> sa
            elif fn == 0x08:  # jr
                return (True, g[rs] & 0xFFFFFFFF)
            else:
                raise NotImplementedError(hex(w))
            return None
        if opn == 0x02 or opn == 0x03:
            return (True, ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
        if opn == 0x01:
            if rt == 0x18:
                self.sa = (g[rs] & 0xF) ^ (imm & 0xF)
                return None
            if rt == 0x19:
                self.sa = ((g[rs] & 0x7) ^ (imm & 0x7)) << 1
                return None
            neg = (g[rs] >> 63) != 0
            taken = neg if rt in (0x00, 0x02, 0x10, 0x12) else not neg
            return (taken, pc + 4 + 4 * simm)
        if opn in (0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x17):
            taken = {0x04: g[rs] == g[rt], 0x05: g[rs] != g[rt], 0x14: g[rs] == g[rt],
                     0x15: g[rs] != g[rt], 0x06: g[rs] == 0 or (g[rs] >> 63),
                     0x07: g[rs] != 0 and not (g[rs] >> 63), 0x16: g[rs] == 0 or (g[rs] >> 63),
                     0x17: g[rs] != 0 and not (g[rs] >> 63)}[opn]
            return (taken, pc + 4 + 4 * simm)
        if opn == 0x09:
            g[rt] = (g[rs] + simm) & MASK64
            return None
        if opn == 0x0F:
            g[rt] = imm << 16
            return None
        if opn == 0x0D:
            g[rt] = g[rs] | imm
            return None
        if opn == 0x0C:
            g[rt] = g[rs] & imm
            return None
        if opn == 0x23:
            g[rt] = self.rd(g[rs] + simm, 4)
            return None
        if opn == 0x2B:
            self.wr(g[rs] + simm, 4, g[rt] & 0xFFFFFFFF)
            return None
        if opn == 0x1E:  # lq: aligned quadword into one 128-bit GPR
            g[rt] = self.rd((g[rs] + simm) & 0xFFFFFFF0, 16)
            return None
        if opn == 0x31:
            self.fpr[rt] = self.rd(g[rs] + simm, 4)
            return None
        if opn == 0x39:
            self.wr(g[rs] + simm, 4, self.fpr[rt])
            return None
        if opn == 0x1C and fn == 0x28 and sa == 27:  # QFSRV rd, rt, rs
            s = self.sa * 8
            g[rd] = g[rt] if s == 0 else (((g[rs] << 128) | g[rt]) >> s) & ((1 << 128) - 1)
            return None
        if opn == 0x11:
            if rs == 0x04:  # mtc1
                self.fpr[rd] = g[rt] & 0xFFFFFFFF
                return None
            if rs == 0x00:  # mfc1: the word is sign-extended into the GPR
                g[rt] = self.fpr[rd] | (0xFFFFFFFF00000000 if self.fpr[rd] & 0x80000000 else 0)
                return None
            if rs == 0x10:  # single arithmetic
                a, b = frombits(self.fpr[rd]), frombits(self.fpr[rt])
                r = {0x00: a + b, 0x01: a - b, 0x02: a * b}.get(fn)
                if fn == 0x03:
                    r = sdiv(a, b)
                if r is None:
                    raise NotImplementedError(hex(w))
                self.fpr[sa] = bits(f32(r)) if r == r else 0x7FC00000
                return None
            raise NotImplementedError(hex(w))
        if opn == 0x12:
            self.cop2(w)
            return None
        raise NotImplementedError(hex(w))

    def cop2(self, w):
        rs, rt, rd, sa, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        dest = (w >> 21) & 15
        fd, fs, ft = sa, rd, rt
        V, acc = self.vf, self.acc
        sel = [i for i in range(4) if dest & (8 >> i)]
        if rs == 1:  # qmfc2
            self.gpr[rt] = int.from_bytes(b"".join(struct.pack("<I", bits(c)) for c in V[rd]), "little")
            return
        if rs == 5:  # qmtc2
            raw = (self.gpr[rt] & ((1 << 128) - 1)).to_bytes(16, "little")
            V[rd] = [struct.unpack("<f", raw[i:i + 4])[0] for i in range(0, 16, 4)]
            return
        if not 0x10 <= rs <= 0x1F:
            raise NotImplementedError(hex(w))
        if fn >= 0x3C:
            index = (sa << 2) | (w & 3)
            if index == 1:  # ADDAy: ACC = VFs + VFt.y
                for i in sel:
                    acc[i] = mac(V[fs][i] + V[ft][1])
                return
            if index == 46:  # OPMULA
                acc[0] = mac(V[fs][1] * V[ft][2])
                acc[1] = mac(V[fs][2] * V[ft][0])
                acc[2] = mac(V[fs][0] * V[ft][1])
                return
            if index == 56:  # DIV Q, VFs.fsf, VFt.ftf
                self.q = vudiv(V[fs][(w >> 21) & 3], V[ft][(w >> 23) & 3])
                return
            raise NotImplementedError(("special2", index))
        if fn in (0x00, 0x01, 0x02, 0x03):  # ADDbc
            k = fn
            for i in sel:
                acc[i] = V[fd][i] = mac(V[fs][i] + V[ft][k])
            return
        if fn == 0x0A:  # MADDz: VFd = ACC + VFs * VFt.z
            for i in sel:
                V[fd][i] = mac(acc[i] + mac(V[fs][i] * V[ft][2]))
            return
        if fn == 0x2A:  # MUL
            for i in sel:
                acc[i] = V[fd][i] = mac(V[fs][i] * V[ft][i])
            return
        if fn == 0x2C:  # SUB
            for i in sel:
                acc[i] = V[fd][i] = mac(V[fs][i] - V[ft][i])
            return
        if fn == 0x2E:  # OPMSUB
            V[fd][0] = mac(acc[0] - mac(V[fs][1] * V[ft][2]))
            V[fd][1] = mac(acc[1] - mac(V[fs][2] * V[ft][0]))
            V[fd][2] = mac(acc[2] - mac(V[fs][0] * V[ft][1]))
            return
        if fn == 0x20:  # ADDq
            for i in sel:
                acc[i] = V[fd][i] = mac(V[fs][i] + self.q)
            return
        raise NotImplementedError(("special1", fn))

    def run(self, entry, limit=400):
        pc = entry
        for _ in range(limit):
            self.pc = pc
            br = self.execute(pc)
            if br is None:
                pc += 4
                continue
            taken, target = br
            likely = (self.words[pc] >> 26) in (0x14, 0x15, 0x16, 0x17) or \
                ((self.words[pc] >> 26) == 0x01 and ((self.words[pc] >> 16) & 31) in (0x02, 0x03, 0x12, 0x13))
            if taken or not likely:
                self.execute(pc + 4)  # delay slot
                if target == RET:
                    return True
                pc = target if taken else pc + 8
            else:
                pc = pc + 8
            if pc not in self.words:
                return pc == RET
        raise RuntimeError("instruction budget exhausted")


def load_words(path):
    words = {}
    for line in open(path, encoding="utf-8-sig"):
        m = re.match(r"^([0-9A-F]{8}): ([0-9A-F]{8})", line)
        if m:
            words[int(m.group(1), 16)] = int(m.group(2), 16)
    return words


def make_case(rng, kind, mode="random"):
    """Build one input set in EE argument order (index 0 = arg 1).
    geo modes: "hit" crosses the triangle interior, "plane" crosses the plane
    outside the triangle, "parallel" stays on one side."""
    def vec(scale=1.0):
        return [f32(rng.uniform(-4, 4) * scale) for _ in range(4)]

    if mode == "random":
        return [vec() for _ in range(8)]
    b = vec(0.5)
    e = [b[i] + f32(rng.uniform(0.2, 3)) for i in range(4)]
    f = [b[i] + f32(rng.uniform(-3, -0.2)) for i in range(4)]
    n = cross(sub(e, b), sub(f, b))
    if mode == "edge":
        # Exactly on an edge or vertex of the first triangle.
        u, v = rng.choice([(0.0, rng.random()), (rng.random(), 0.0), (rng.random(), 1 - rng.random())])
        h = [f32(b[i] + u * (e[i] - b[i]) + v * (f[i] - b[i])) for i in range(4)]
    elif mode == "tiny":
        # Products near the 2^-17 epsilon exercise the degenerate test.
        e = [b[i] + f32(rng.uniform(1e-5, 4e-5)) for i in range(4)]
        f = [b[i] - f32(rng.uniform(1e-5, 4e-5)) for i in range(4)]
        n = cross(sub(e, b), sub(f, b))
        h = [b[i] + f32(rng.uniform(-1e-5, 1e-5)) for i in range(4)]
    elif mode == "coplanar":
        # Both endpoints in the triangle plane.
        h = [b[i] + f32(rng.uniform(-1, 1)) for i in range(4)]
    elif mode == "hit":
        u, v = rng.uniform(1.2, 2.0), rng.uniform(-0.8, 0.2)
        h = [b[i] + u * (e[i] - b[i]) + v * (f[i] - b[i]) for i in range(4)]
    else:
        h = [b[i] + f32(rng.uniform(-2, 2)) for i in range(4)]
    t1, t2 = f32(rng.uniform(0.2, 2)), f32(rng.uniform(0.2, 2))
    a = [h[i] + n[i] * t1 for i in range(4)]
    if mode == "parallel":
        d = [a[i] + f32(rng.uniform(-2, 2)) for i in range(4)]
    elif mode == "coplanar":
        d = [h[i] + f32(rng.uniform(-2, 2)) for i in range(4)]
    elif mode == "tiny":
        d = [h[i] - n[i] * t2 for i in range(4)]
    else:
        d = [h[i] - n[i] * t2 for i in range(4)]
    return [[f32(c) for c in x] if x is not None else None for x in (a, None, d, n, b, e, f, vec(0.5))]


def sub(a, b):
    return [f32(a[i] - b[i]) for i in range(4)]


def cross(a, b):
    return [f32(a[1] * b[2] - a[2] * b[1]), f32(a[2] * b[0] - a[0] * b[2]),
            f32(a[0] * b[1] - a[1] * b[0]), 0.0]


def run_case(words, kind, vectors, g_null=False):
    """kind 1 = 0014D6E0 (6 vectors, out at arg8/9/10); kind 2 = 0014D8C0."""
    ee = EE(words)
    rng = random.Random(1)
    base = 0x1000
    ptr = []
    for v in vectors:
        if v is None:
            ptr.append(0)
            continue
        # Unaligned by 5 bytes inside a private 0x40-byte window so the
        # funnel shift reads only this vector's padding.
        a = base + 0x40 * len(ptr) + 5
        for i in range(0x40):
            ee.wr(base + 0x40 * len(ptr) + i, 1, 0)
        for i, c in enumerate(v):
            ee.putf(a + 4 * i, c)
        ptr.append(a)
    sp = 0x7F00
    ee.gpr[REG["sp"]] = sp
    ee.gpr[REG["ra"]] = RET
    outs = [0x8000, 0x8010, 0x8020]
    for a in outs:
        ee.wr(a, 4, 0x7FBADF00)  # sentinel
    if kind == 1:
        entry = 0x14D6E0
        ee.gpr[REG["a0"]] = ptr[0]
        ee.gpr[REG["a2"]] = ptr[2]
        ee.gpr[REG["a3"]] = ptr[3]
        ee.gpr[REG["t0"]] = ptr[4]
        ee.gpr[REG["t1"]] = ptr[5]
        ee.gpr[REG["t2"]] = ptr[6]
        ee.gpr[REG["t3"]] = outs[0]
        ee.wr(sp, 4, outs[1])
        ee.wr(sp + 8, 4, outs[2])
    else:
        entry = 0x14D8C0
        ee.gpr[REG["a0"]] = ptr[0]
        ee.gpr[REG["a2"]] = ptr[2]
        ee.gpr[REG["a3"]] = ptr[3]
        ee.gpr[REG["t0"]] = ptr[4]
        ee.gpr[REG["t1"]] = ptr[5]
        ee.gpr[REG["t2"]] = ptr[6]
        ee.gpr[REG["t3"]] = 0 if g_null else ptr[7]
        ee.wr(sp, 4, outs[0])
        ee.wr(sp + 8, 4, outs[1])
        ee.wr(sp + 16, 4, outs[2])
    # Poison the VU state: nothing in the routine may depend on it.
    for r in range(1, 32):
        ee.vf[r] = [frombits(rng.randrange(1 << 32)) for _ in range(4)]
    ee.acc = [frombits(rng.randrange(1 << 32)) for _ in range(4)]
    ee.q = 12345.0
    ee.fpr = [rng.randrange(1 << 32) for _ in range(32)]
    if not ee.run(entry):
        raise RuntimeError("did not return")
    code = ee.gpr[REG["v0"]]
    return {"code": code, "out": [ee.rd(a, 4) for a in outs]}


def main():
    """Write fixtures (inputs) and expected (guest code and output words)."""
    words = load_words(sys.argv[1])
    out_prefix = sys.argv[2]
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 200
    rng = random.Random(int(sys.argv[4]) if len(sys.argv) > 4 else 7)
    fixtures, expected = [], []
    for i in range(count):
        mode = ("random", "hit", "plane", "parallel", "edge", "tiny", "coplanar")[i % 7]
        for kind in (1, 2):
            vectors = make_case(rng, kind, mode)
            variants = [False, True] if kind == 2 else [False]
            for g_null in variants:
                try:
                    res = run_case(words, kind, vectors, g_null)
                except RuntimeError as exc:
                    raise SystemExit(f"case {i} kind {kind}: {exc}")
                case = {"kind": kind, "g_null": g_null,
                        "in": [[bits(c) for c in v] if v else None for v in vectors]}
                fixtures.append(case)
                expected.append(dict(case, code=res["code"], out=res["out"]))
    json.dump(fixtures, open(out_prefix + "-fixtures.json", "w"))
    json.dump(expected, open(out_prefix + "-expected.json", "w"))
    codes = {}
    for c in expected:
        key = (c["kind"], c["g_null"], c["code"])
        codes[key] = codes.get(key, 0) + 1
    print(len(expected), "cases;", sorted(codes.items()))


if __name__ == "__main__":
    main()
