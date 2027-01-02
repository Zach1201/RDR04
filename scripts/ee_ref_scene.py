#!/usr/bin/env python3
"""Narrow EE interpreter for the scene broadphase / candidate-traversal listings.

Executes the real instruction words of 002BD528, 002B1438, 002B1D88 and
002ACA90 (analysis/query-enum.txt, scene-helper-2b1438.txt,
scene-helper-2b1d88.txt, scene-candidate-2aca90.txt).  Only the instruction
subset these functions use is implemented; an unknown word raises.

Guest callees whose words are not in the bundle (002B1CE0, 002B1760,
001A2720) and manager-table slots are supplied as explicit hooks at their
entry pc.  Hooks stand for unrecovered guest code and are never a claim.

GPRs are 64-bit (n32); only the low half of a quadword load/store is
modelled because the saved t0..t2 values are 32-bit scalars.  Addresses are
the low 32 bits.  Floats are IEEE single precision.  COP1 funct 0x34/0x36 are
the ordered comparisons (false when unordered); 0x3C/0x3E are the
unordered-true forms.  The project disassembler prints both as c.lt.s/c.le.s.
"""
import re
import struct

MASK64 = (1 << 64) - 1
REG = {"zero": 0, "at": 1, "v0": 2, "v1": 3, "a0": 4, "a1": 5, "a2": 6, "a3": 7,
       "t0": 8, "t1": 9, "t2": 10, "t3": 11, "t4": 12, "t5": 13, "t6": 14, "t7": 15,
       "s0": 16, "s1": 17, "s2": 18, "s3": 19, "s4": 20, "s5": 21, "s6": 22, "s7": 23,
       "t8": 24, "t9": 25, "k0": 26, "k1": 27, "gp": 28, "sp": 29, "s8": 30, "ra": 31}
STOP = 0xDEADBEE0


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


def s32(v):
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def s64(v):
    v &= MASK64
    return v - (1 << 64) if v >> 63 else v


def parse_listing(path):
    """Return {pc: word} from 'ADDRESS: WORD  text' lines."""
    words = {}
    with open(path, encoding="utf-8-sig", errors="replace") as handle:
        for line in handle:
            m = re.match(r"^([0-9A-Fa-f]{8}):\s+([0-9A-Fa-f]{8})\b", line)
            if m:
                words[int(m.group(1), 16)] = int(m.group(2), 16)
    return words


class EE:
    def __init__(self, words):
        self.words = dict(words)
        self.mem = {}
        self.gpr = [0] * 32
        self.fpr = [0] * 32
        self.fcc = 0
        self.hi = self.lo = 0
        self.hooks = {}          # pc -> callable(ee) -> next pc
        self.calls = []          # (pc, a0, a1, a2, a3, f12) at every hook call
        self.steps = 0
        self.limit = 2_000_000

    # ---- memory -------------------------------------------------------
    def rd(self, a, n):
        return int.from_bytes(bytes(self.mem.get((a + i) & 0xFFFFFFFF, 0) for i in range(n)), "little")

    def wr(self, a, n, v):
        for i in range(n):
            self.mem[(a + i) & 0xFFFFFFFF] = (v >> (8 * i)) & 0xFF

    def putf(self, a, x):
        self.wr(a, 4, bits(x))

    def getf(self, a):
        return frombits(self.rd(a, 4))

    def r(self, name):
        return self.gpr[REG[name]]

    def set(self, name, v):
        self.gpr[REG[name]] = v & MASK64

    # ---- execution ----------------------------------------------------
    def run(self, entry, max_steps=None):
        self.limit = max_steps or self.limit
        pc, npc = entry, entry + 4
        while pc != STOP:
            self.steps += 1
            if self.steps > self.limit:
                raise RuntimeError(f"instruction limit at {pc:08X}")
            if pc in self.hooks:
                self.calls.append((pc, self.r("a0"), self.r("a1"), self.r("a2"), self.r("a3"),
                                   self.fpr[12]))
                nxt = self.hooks[pc](self) & 0xFFFFFFFF
                pc, npc = nxt, nxt + 4
                continue
            if pc not in self.words:
                raise RuntimeError(f"no word at {pc:08X}")
            taken, target, likely = self.exec_one(pc, self.words[pc])
            after = npc + 4
            if taken:
                # The delay slot at npc executes on the way to the target.
                if npc in self.hooks:
                    self.hooks[npc](self)
                elif npc in self.words:
                    self.exec_one(npc, self.words[npc])
                else:
                    raise RuntimeError(f"no word at {npc:08X}")
                pc, npc = target & 0xFFFFFFFF, (target & 0xFFFFFFFF) + 4
            elif likely:
                pc, npc = after, after + 4
            else:
                pc, npc = npc, after
        return self.r("v0") & 0xFFFFFFFF

    def exec_one(self, pc, w):
        """Execute one instruction. Returns (taken, target, likely)."""
        opn = w >> 26
        rs, rt, rd, sa, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        imm = w & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        g = self.gpr
        f = self.fpr
        branch = lambda t, l=False: (t, pc + 4 + 4 * simm, l)
        if opn == 0x00:
            if fn == 0x00:   # sll (nop when w == 0)
                if w:
                    g[rd] = (g[rt] & 0xFFFFFFFF) << sa
            elif fn == 0x02:  # srl
                g[rd] = (g[rt] & 0xFFFFFFFF) >> sa
            elif fn == 0x03:  # sra
                g[rd] = s32(g[rt] & 0xFFFFFFFF) >> sa
            elif fn == 0x04:  # sllv
                g[rd] = (g[rt] & 0xFFFFFFFF) << (g[rs] & 31)
            elif fn == 0x06:  # srlv
                g[rd] = (g[rt] & 0xFFFFFFFF) >> (g[rs] & 31)
            elif fn == 0x07:  # srav
                g[rd] = s32(g[rt] & 0xFFFFFFFF) >> (g[rs] & 31)
            elif fn == 0x08:  # jr
                return (True, g[rs] & 0xFFFFFFFF, False)
            elif fn == 0x09:  # jalr
                target = g[rs] & 0xFFFFFFFF
                g[rd] = (pc + 8) & 0xFFFFFFFF
                return (True, target, False)
            elif fn == 0x0A:  # movz
                if (g[rt] & MASK64) == 0:
                    g[rd] = g[rs]
            elif fn == 0x0B:  # movn
                if (g[rt] & MASK64) != 0:
                    g[rd] = g[rs]
            elif fn == 0x10:  # mfhi
                g[rd] = self.hi
            elif fn == 0x11:  # mthi
                self.hi = g[rs]
            elif fn == 0x12:  # mflo
                g[rd] = self.lo
            elif fn == 0x13:  # mtlo
                self.lo = g[rs]
            elif fn == 0x18:  # mult: HI/LO, and the low word to rd when rd != 0
                p = s32(g[rs] & 0xFFFFFFFF) * s32(g[rt] & 0xFFFFFFFF)
                self.lo, self.hi = p & 0xFFFFFFFF, (p >> 32) & 0xFFFFFFFF
                if rd:
                    g[rd] = s32(self.lo) & MASK64
            elif fn == 0x19:  # multu
                p = (g[rs] & 0xFFFFFFFF) * (g[rt] & 0xFFFFFFFF)
                self.lo, self.hi = p & 0xFFFFFFFF, (p >> 32) & 0xFFFFFFFF
            elif fn in (0x20, 0x21):  # add / addu (32-bit)
                g[rd] = (g[rs] + g[rt]) & 0xFFFFFFFF
            elif fn in (0x22, 0x23):  # sub / subu
                g[rd] = (g[rs] - g[rt]) & 0xFFFFFFFF
            elif fn == 0x24:
                g[rd] = g[rs] & g[rt]
            elif fn == 0x25:
                g[rd] = g[rs] | g[rt]
            elif fn == 0x26:
                g[rd] = g[rs] ^ g[rt]
            elif fn == 0x27:
                g[rd] = ~(g[rs] | g[rt]) & MASK64
            elif fn == 0x2A:  # slt
                g[rd] = 1 if s64(g[rs]) < s64(g[rt]) else 0
            elif fn == 0x2B:  # sltu
                g[rd] = 1 if (g[rs] & MASK64) < (g[rt] & MASK64) else 0
            elif fn == 0x2D:  # daddu
                g[rd] = (g[rs] + g[rt]) & MASK64
            elif fn == 0x2F:  # dsubu
                g[rd] = (g[rs] - g[rt]) & MASK64
            elif fn == 0x38:  # dsll
                g[rd] = (g[rt] << sa) & MASK64
            elif fn == 0x3A:  # dsrl
                g[rd] = (g[rt] & MASK64) >> sa
            elif fn == 0x3B:  # dsra
                g[rd] = s64(g[rt]) >> sa
            elif fn == 0x3C:  # dsll32
                g[rd] = (g[rt] << (sa + 32)) & MASK64
            elif fn == 0x3E:  # dsrl32
                g[rd] = (g[rt] & MASK64) >> (sa + 32)
            elif fn == 0x3F:  # dsra32
                g[rd] = s64(g[rt]) >> (sa + 32)
            else:
                raise NotImplementedError(f"{pc:08X}: {w:08X}")
            g[0] = 0
            return (False, 0, False)
        if opn == 0x01:  # REGIMM
            neg = (g[rs] >> 63) != 0
            if rt in (0x00, 0x02, 0x10, 0x12):
                taken = neg
            elif rt in (0x01, 0x03, 0x11, 0x13):
                taken = not neg
            else:
                raise NotImplementedError(f"{pc:08X}: {w:08X}")
            if rt in (0x10, 0x11, 0x12, 0x13):
                g[31] = (pc + 8) & 0xFFFFFFFF
            return branch(taken, rt in (0x02, 0x03, 0x12, 0x13))
        if opn in (0x02, 0x03):  # j / jal
            if opn == 0x03:
                g[31] = (pc + 8) & 0xFFFFFFFF
            return (True, ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2), False)
        if opn in (0x04, 0x14):  # beq / beql
            return branch((g[rs] & MASK64) == (g[rt] & MASK64), opn == 0x14)
        if opn in (0x05, 0x15):  # bne / bnel
            return branch((g[rs] & MASK64) != (g[rt] & MASK64), opn == 0x15)
        if opn in (0x06, 0x16):  # blez / blezl
            return branch(s64(g[rs]) <= 0, opn == 0x16)
        if opn in (0x07, 0x17):  # bgtz / bgtzl
            return branch(s64(g[rs]) > 0, opn == 0x17)
        if opn in (0x08, 0x09):  # addi / addiu
            g[rt] = (g[rs] + simm) & MASK64
            return (False, 0, False)
        if opn == 0x0A:  # slti
            g[rt] = 1 if s64(g[rs]) < simm else 0
            return (False, 0, False)
        if opn == 0x0B:  # sltiu
            g[rt] = 1 if (g[rs] & MASK64) < (simm & MASK64) else 0
            return (False, 0, False)
        if opn == 0x0C:
            g[rt] = g[rs] & imm
            return (False, 0, False)
        if opn == 0x0D:
            g[rt] = g[rs] | imm
            return (False, 0, False)
        if opn == 0x0E:
            g[rt] = g[rs] ^ imm
            return (False, 0, False)
        if opn == 0x0F:  # lui
            g[rt] = imm << 16
            return (False, 0, False)
        if opn == 0x1A or opn == 0x1B:  # ldl / ldr (little-endian EE)
            a = (g[rs] & 0xFFFFFFFF) + simm
            k, aligned = a & 7, a & ~7
            if opn == 0x1A:
                n = k + 1
                low = self.rd(aligned, 8) & ((1 << (8 * n)) - 1)
                g[rt] = (low << (64 - 8 * n)) | (g[rt] & ((1 << (64 - 8 * n)) - 1))
            else:
                n = 8 - k
                g[rt] = (self.rd(aligned, 8) >> (8 * k)) | (g[rt] & ~((1 << (8 * n)) - 1) & MASK64)
            return (False, 0, False)
        if opn in (0x2C, 0x2D):  # sdl / sdr
            a = (g[rs] & 0xFFFFFFFF) + simm
            k, aligned = a & 7, a & ~7
            v = g[rt] & MASK64
            if opn == 0x2C:
                n = k + 1
                self.wr(aligned, n, v >> (64 - 8 * n))
            else:
                n = 8 - k
                self.wr(a, n, v & ((1 << (8 * n)) - 1))
            return (False, 0, False)
        if opn == 0x1E:  # lq (low 64 bits modelled)
            g[rt] = self.rd((g[rs] & 0xFFFFFFFF) + simm, 8)
            return (False, 0, False)
        if opn == 0x1F:  # sq (low 64 bits modelled)
            a = (g[rs] & 0xFFFFFFFF) + simm
            self.wr(a, 8, g[rt] & MASK64)
            self.wr(a + 8, 8, 0)
            return (False, 0, False)
        if opn == 0x37:  # ld
            g[rt] = self.rd((g[rs] & 0xFFFFFFFF) + simm, 8)
            return (False, 0, False)
        if opn == 0x3F:  # sd
            self.wr((g[rs] & 0xFFFFFFFF) + simm, 8, g[rt] & MASK64)
            return (False, 0, False)
        if opn in (0x20, 0x21, 0x23, 0x24, 0x25):  # lb / lh / lw / lbu / lhu
            a = (g[rs] & 0xFFFFFFFF) + simm
            if opn == 0x24:
                g[rt] = self.rd(a, 1)
            elif opn == 0x20:
                v = self.rd(a, 1)
                g[rt] = v | 0xFFFFFF00 if v & 0x80 else v
            elif opn == 0x25:
                g[rt] = self.rd(a, 2)
            elif opn == 0x21:
                v = self.rd(a, 2)
                g[rt] = v | 0xFFFF0000 if v & 0x8000 else v
            else:
                g[rt] = self.rd(a, 4)
            return (False, 0, False)
        if opn in (0x28, 0x29, 0x2B):  # sb / sh / sw
            n = {0x28: 1, 0x29: 2, 0x2B: 4}[opn]
            self.wr((g[rs] & 0xFFFFFFFF) + simm, n, g[rt] & ((1 << (8 * n)) - 1))
            return (False, 0, False)
        if opn == 0x31:  # lwc1
            f[rt] = self.rd((g[rs] & 0xFFFFFFFF) + simm, 4)
            return (False, 0, False)
        if opn == 0x39:  # swc1
            self.wr((g[rs] & 0xFFFFFFFF) + simm, 4, f[rt])
            return (False, 0, False)
        if opn == 0x11:  # COP1
            sub = rs
            if sub == 0x00:    # mfc1
                g[rt] = f[rd]
            elif sub == 0x04:  # mtc1
                f[rd] = g[rt] & 0xFFFFFFFF
            elif sub == 0x02:  # cfc1
                g[rt] = self.fcc
            elif sub == 0x06:  # ctc1
                self.fcc = g[rt] & 1
            elif sub == 0x08:  # bc1f / bc1t / bc1fl / bc1tl (cc field is zero here)
                if (w >> 18) & 7:
                    raise NotImplementedError(f"{pc:08X}: {w:08X}")
                if rt == 0x00:
                    return branch(self.fcc == 0, False)
                if rt == 0x01:
                    return branch(self.fcc == 1, False)
                if rt == 0x02:
                    return branch(self.fcc == 0, True)
                if rt == 0x03:
                    return branch(self.fcc == 1, True)
                raise NotImplementedError(f"{pc:08X}: {w:08X}")
            elif sub == 0x10:  # fmt = single
                ft, fs, fd = rt, rd, sa
                a, b = frombits(f[fs]), frombits(f[ft])
                unordered = a != a or b != b
                if fn in (0x00, 0x01, 0x02, 0x03):
                    if fn == 0x00:
                        r = a + b
                    elif fn == 0x01:
                        r = a - b
                    elif fn == 0x02:
                        r = a * b
                    else:
                        r = float("nan") if b == 0 else a / b
                    try:
                        f[fd] = bits(f32(r))
                    except (OverflowError, ValueError):
                        f[fd] = bits(float("inf") if r > 0 else float("-inf"))
                elif fn == 0x05:  # abs.s
                    f[fd] = f[fs] & 0x7FFFFFFF
                elif fn == 0x06:  # mov.s
                    f[fd] = f[fs]
                elif fn == 0x07:  # neg.s
                    f[fd] = f[fs] ^ 0x80000000
                elif fn == 0x20:  # cvt.s.w
                    f[fd] = bits(float(s32(f[fs])))
                elif fn == 0x24:  # cvt.w.s (truncate)
                    f[fd] = int(a) & 0xFFFFFFFF if -2147483648.0 <= a < 2147483648.0 else 0x7FFFFFFF
                elif fn == 0x32:  # c.eq.s
                    self.fcc = 1 if a == b else 0
                elif fn == 0x34:  # c.olt.s (ordered)
                    self.fcc = 1 if (not unordered and a < b) else 0
                elif fn == 0x36:  # c.ole.s (ordered)
                    self.fcc = 1 if (not unordered and a <= b) else 0
                elif fn == 0x3C:  # c.lt.s (unordered true)
                    self.fcc = 1 if (unordered or a < b) else 0
                elif fn == 0x3E:  # c.le.s (unordered true)
                    self.fcc = 1 if (unordered or a <= b) else 0
                else:
                    raise NotImplementedError(f"{pc:08X}: {w:08X}")
            else:
                raise NotImplementedError(f"{pc:08X}: {w:08X}")
            return (False, 0, False)
        raise NotImplementedError(f"{pc:08X}: {w:08X}")


def listing(*paths):
    words = {}
    for path in paths:
        words.update(parse_listing(path))
    return words
