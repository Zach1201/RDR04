#!/usr/bin/env python3
"""Bounded offline check of the array-motion caller's post-query dispatch.

The query and both downstream services are fixtures, not gameplay behavior.
Run: py -3 -B tools/check_motion_impact.py [path/to/stage2.bin]
"""
import argparse
from pathlib import Path
from struct import unpack_from

BASE = 0x100000
START, STOP = 0x468DF8, 0x468E5C
QUERY, ALLOC, DISPATCH = 0x2BF168, 0x340EB8, 0xF00100
MANAGER, TABLE, OWNER, ARRAY, BODY = 0x1000, 0x2000, 0x3000, 0x4000, 0x5000
OBJ, VTABLE, SP = 0x6000, 0x6500, 0x8000
GLOBAL = 0x4F9F98
MASK = (1 << 64) - 1


def signed(x, bits):
    return x - (1 << bits) if x & (1 << (bits - 1)) else x


def run(words, result, slot=QUERY):
    mem = bytearray(0x9000)
    def put(addr, value, width=4):
        if addr < 0 or addr + width > len(mem):
            raise AssertionError(f"invalid write {addr:X}")
        mem[addr:addr + width] = (value & ((1 << (8 * width)) - 1)).to_bytes(width, "little")
    def get(addr, width=4):
        if addr < 0 or addr + width > len(mem):
            raise AssertionError(f"invalid read {addr:X}")
        return int.from_bytes(mem[addr:addr + width], "little")

    put(MANAGER + 0x84, TABLE)
    put(TABLE + 0xE4, slot)
    put(OWNER + 0x120, ARRAY)
    put(ARRAY + 8, BODY)
    put(BODY + 0x280, 0xA5, 1)
    put(OBJ + 0x60, VTABLE)
    put(VTABLE + 0x20, DISPATCH)
    mem[SP + 0x54:SP + 0x60] = bytes.fromhex("0123456789abcdef76543210")
    mem[OBJ:OBJ + 16] = b"\xCC" * 16
    r = [0] * 32
    r[4:11] = [MANAGER, SP + 0x30, SP + 0x50, 0, 0x110F, 0xFFFFFFFF, 0]
    r[12], r[16], r[19], r[29] = MANAGER, 8, OWNER, SP
    pc, pending, calls = START, None, []
    for _ in range(64):
        if pc == STOP:
            return (tuple(calls), get(BODY + 0x280, 1), bytes(mem[OBJ:OBJ + 16]), r[29])
        if pc in (QUERY, ALLOC, DISPATCH):
            if pc == QUERY:
                calls.append((pc, r[31], tuple(r[4:11])))
                r[2] = result
            elif pc == ALLOC:
                calls.append((pc, r[31], tuple(r[4:6]), get(BODY + 0x280, 1)))
                r[2] = OBJ
            else:
                calls.append((pc, r[31], r[4], bytes(mem[OBJ:OBJ + 16])))
            pc = r[31]
            continue
        if pc not in words:
            raise AssertionError(f"out-of-slice PC {pc:08X}")
        w = words[pc]
        op, rs, rt, rd = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        imm = signed(w & 0xFFFF, 16)
        addr = (r[rs] + imm) & MASK
        after, pending = (pending if pending is not None else pc + 4), None
        if w == 0:
            pass
        elif op == 0 and w & 63 in (0x21, 0x2D):
            value = (r[rs] + r[rt]) & MASK
            r[rd] = (signed(value & 0xFFFFFFFF, 32) & MASK) if w & 63 == 0x21 else value
        elif op == 0 and w & 63 == 9:
            pending, r[rd] = r[rs], pc + 8
        elif op == 3:
            pending, r[31] = ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2), pc + 8
        elif op in (4, 5):
            if (r[rs] == r[rt]) == (op == 4):
                pending = pc + 4 + 4 * imm
        elif op == 9:
            r[rt] = signed(addr & 0xFFFFFFFF, 32) & MASK
        elif op == 12:
            r[rt] = r[rs] & (w & 0xFFFF)
        elif op == 15:
            r[rt] = signed((w & 0xFFFF) << 16, 32) & MASK
        elif op == 35:
            value = 0x7000 if addr == GLOBAL else get(addr)
            r[rt] = signed(value, 32) & MASK
        elif op in (40, 43):
            put(addr, r[rt], 1 if op == 40 else 4)
        elif op in (26, 27, 44, 45):  # little-endian ldl/ldr/sdl/sdr
            base, offset = addr & ~7, addr & 7
            reg = bytearray(r[rt].to_bytes(8, "little"))
            if op in (26, 44):
                pairs = [(i, 7 - offset + i) for i in range(offset + 1)]
            else:
                pairs = [(i, i - offset) for i in range(offset, 8)]
            for m, n in pairs:
                if op in (26, 27):
                    reg[n] = get(base + m, 1)
                else:
                    put(base + m, reg[n], 1)
            if op in (26, 27):
                r[rt] = int.from_bytes(reg, "little")
        else:
            raise AssertionError(f"unexpected instruction {pc:08X}: {w:08X}")
        r[0], pc = 0, after
    raise AssertionError("instruction budget exceeded")


def reference(result):
    payload = bytes.fromhex("0123456789abcdef76543210")
    calls = [(QUERY, 0x468E08, (MANAGER, SP + 0x30, SP + 0x50, 0, 0x110F, 0xFFFFFFFF, 15))]
    obj = b"\xCC" * 16
    flag = 0xA5
    if result & 0xFF:
        flag = 0
        calls.append((ALLOC, 0x468E30, (0x7000, 7), 0))
        obj = b"\xCC" * 4 + payload
        calls.append((DISPATCH, 0x468E5C, OBJ, obj))
    return tuple(calls), flag, obj, SP


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage2", nargs="?", type=Path,
                        default=Path(__file__).resolve().parents[1] / "analysis" / "stage2.bin")
    data = parser.parse_args().stage2.read_bytes()
    if len(data) < STOP - BASE:
        raise ValueError("short stage2 image")
    if unpack_from("<I", data, 0x5071C8 + 0xE4 - BASE)[0] != QUERY:
        raise ValueError("local manager table +E4 does not select the query")
    for pc,word in ((0x468d98,0x3c09ffff),(0x468db0,0x0000382d),
                    (0x468dc0,0x2408110f),(0x468dc8,0x3529ffff),(0x468e04,0x240a000f)):
        if unpack_from("<I",data,pc-BASE)[0]!=word:
            raise ValueError(f"Unexpected motion query filter at {pc:08X}")
    words = {pc: unpack_from("<I", data, pc - BASE)[0] for pc in range(START, STOP, 4)}
    for result in (0, 1, 0x100, 0x101, 0x80000000, 0xFFFFFFFF):
        actual, expected = run(words, result), reference(result)
        if actual != expected:
            raise AssertionError(f"query result {result:X}: {actual!r} != {expected!r}")
    try:
        run(words, 1, slot=0xF00200)
    except AssertionError as exc:
        if "out-of-slice PC 00F00200" not in str(exc):
            raise
    else:
        raise AssertionError("unknown query target was not rejected")
    print("PASS: 6 array-motion query return gates, downstream calls, copy and body flag; unknown target rejected")
    print("Scope: 00468DF8..00468E58; external targets stubbed; no impact semantics inferred.")


if __name__ == "__main__":
    main()
