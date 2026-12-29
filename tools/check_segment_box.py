"""Differentially run the local 002B1760 words against geometry_segment_box.

The MIPS side is the real helper extracted from the local stage-2 image.
Only its direction-table memory is fixture-owned; the comparison is limited
to the recovered status and clipped entry point written through a2.
"""
import ctypes
import math
import random
import struct
from pathlib import Path

from check_assets_arm import check

ROOT = Path(__file__).resolve().parent.parent
START = 0x2B1760
IMAGE_BASE = 0x100000
TABLE = 0x74F428
RAM_SIZE = 0x800000
RETURN = 0x7FFFF0
MASK = 0xFFFFFFFF


def f32(x):
    try:
        return struct.unpack("<f", struct.pack("<f", x))[0]
    except OverflowError:
        return math.copysign(math.inf, x)


def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def value(x):
    return struct.unpack("<f", struct.pack("<I", x & MASK))[0]


def signed(x):
    x &= MASK
    return x - 0x100000000 if x & 0x80000000 else x


class Memory:
    def __init__(self, image):
        self.ram = bytearray(RAM_SIZE)
        offset = IMAGE_BASE
        self.ram[offset:offset + len(image)] = image

    def read(self, address, width):
        if address < 0 or address + width > len(self.ram):
            raise ValueError(f"read {address:x}")
        return int.from_bytes(self.ram[address:address + width], "little")

    def write(self, address, width, data):
        if address < 0 or address + width > len(self.ram):
            raise ValueError(f"write {address:x}")
        self.ram[address:address + width] = (data & ((1 << (8 * width)) - 1)).to_bytes(
            width, "little"
        )

    def floats(self, address, count):
        return tuple(value(self.read(address + 4 * i, 4)) for i in range(count))


def run_mips(image, lower, upper, start, end):
    mem = Memory(image)
    box, segment, point, direction = 0x1000, 0x2000, 0x3000, 0x4000
    for address, values in ((box, lower + upper), (segment, (0,) + start + end)):
        for i, item in enumerate(values):
            data = item if address == segment and i == 0 else bits(float(item))
            mem.write(address + 4 * i, 4, data)

    # 002B1760 reads this table only for the a3 result. Its values do not
    # affect the clipped point, so they can be deterministic fixture data.
    table = ((1, 0, 0), (-1, 0, 0), (0, 1, 0),
             (0, -1, 0), (0, 0, 1), (0, 0, -1))
    for index, vector in enumerate(table):
        for axis, item in enumerate(vector):
            mem.write(TABLE + index * 12 + axis * 4, 4, bits(float(item)))

    r = [0] * 32
    f = [0.0] * 32
    r[4], r[5], r[6], r[7], r[29], r[31] = (
        box, segment, point, direction, 0x7FF000, RETURN
    )
    cond = False
    pc, nxt = START, START + 4
    trace = []
    for _ in range(1000):
        if pc == RETURN:
            break
        trace.append(pc)
        word = mem.read(pc, 4)
        op = word >> 26
        rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        imm = word & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        jump = None

        if op == 0:
            fn = word & 63
            if fn == 0x00:
                pass
            elif fn in (0x21, 0x2D):       # addu / daddu
                r[rd] = (r[rs] + r[rt]) & MASK
            elif fn == 0x08:               # jr
                jump = r[rs]
            elif fn == 0x18:               # EE three-operand mult
                r[rd] = (r[rs] * r[rt]) & MASK
            else:
                raise ValueError(f"special {fn:02x} at {pc:08x}")
        elif op == 1:                       # bltz
            if rt != 0:
                raise ValueError(f"regimm {rt} at {pc:08x}")
            if signed(r[rs]) < 0:
                jump = nxt + 4 * simm
        elif op in (4, 5):                  # beq / bne
            taken = r[rs] == r[rt] if op == 4 else r[rs] != r[rt]
            if taken:
                jump = nxt + 4 * simm
        elif op == 8 or op == 9:            # addi / addiu
            r[rt] = (r[rs] + simm) & MASK
        elif op == 15:                      # lui
            r[rt] = imm << 16
        elif op == 17:
            fmt = rs
            fs, fd = (word >> 11) & 31, (word >> 6) & 31
            fn = word & 63
            if fmt == 0:                   # mfc1
                r[rt] = bits(f[rd])
            elif fmt == 4:                 # mtc1
                f[rd] = value(r[rt])
            elif fmt == 8 and rt <= 3:     # bc1{f,t}{l}
                likely = rt >= 2
                target_true = (rt & 1) != 0
                taken = cond == target_true
                if taken:
                    jump = nxt + 4 * simm
                elif likely:
                    nxt += 4
            elif fmt == 16:
                ft = rt
                if fn == 0x00:
                    f[fd] = f32(f[fs] + f[ft])
                elif fn == 0x01:
                    f[fd] = f32(f[fs] - f[ft])
                elif fn == 0x02:
                    f[fd] = f32(f[fs] * f[ft])
                elif fn == 0x03:
                    f[fd] = f32(f[fs] / f[ft])
                elif fn == 0x06:
                    f[fd] = f[fs]
                elif fn == 0x32:
                    cond = f[fs] == f[ft]
                elif fn == 0x34:
                    cond = f[fs] < f[ft]
                elif fn == 0x36:
                    cond = f[fs] <= f[ft]
                else:
                    raise ValueError(f"cop1 fn {fn:02x} at {pc:08x}")
            else:
                raise ValueError(f"cop1 fmt {fmt} at {pc:08x}")
        elif op == 49:                      # lwc1
            f[rt] = value(mem.read((r[rs] + simm) & MASK, 4))
        elif op == 57:                      # swc1
            mem.write((r[rs] + simm) & MASK, 4, bits(f[rt]))
        else:
            raise ValueError(f"op {op} at {pc:08x}: {word:08x}")

        r[0] = 0
        pc, nxt = nxt, nxt + 4
        if jump is not None:
            nxt = jump
    else:
        raise ValueError("002B1760 instruction budget")
    check(pc == RETURN, f"002B1760 did not return: {[hex(x) for x in trace[-8:]]}")
    return bool(r[2]), mem.floats(point, 3), mem.floats(direction, 3)


def native_box(dll, lower, upper, start, end):
    packet = struct.pack("<12f", *(lower + upper + start + end))
    arg = ctypes.create_string_buffer(packet, len(packet))
    out = ctypes.create_string_buffer(b"\xA5" * 20, 20)
    status = dll.probe_box(arg, out)
    return status, struct.unpack("<5f", out.raw)


def main():
    image = (ROOT / "analysis" / "stage2.bin").read_bytes()
    dll = ctypes.CDLL(str(ROOT / "analysis" / "geometry-test.dll"))
    cases = [
        ((-1, -2, -3), (2, 3, 4), (-2, 0, 0), (4, 0, 0)),
        ((-1, -2, -3), (2, 3, 4), (0, -4, 0), (0, 4, 0)),
        ((-1, -2, -3), (2, 3, 4), (0, 0, -5), (0, 0, 5)),
        ((-1, -1, -1), (1, 1, 1), (-2, -2, -2), (2, 2, 2)),
        ((-1, -1, -1), (1, 1, 1), (-2, 2, 0), (2, 2, 0)),
        ((-1, -1, -1), (1, 1, 1), (0, 2, 0), (0, 3, 0)),
        ((-1, -1, -1), (1, 1, 1), (-2, 0, 0), (-2, 0, 0)),
    ]
    rng = random.Random(0x2B1760)
    for _ in range(128):
        lower = (-2.0, -1.5, -3.0)
        upper = (1.0, 2.5, 2.0)
        start = tuple(f32(rng.uniform(-6, 6)) for _ in range(3))
        end = tuple(f32(rng.uniform(-6, 6)) for _ in range(3))
        if all(lower[i] <= start[i] <= upper[i] for i in range(3)):
            start = (start[0] - 4.0, start[1], start[2])
        cases.append((lower, upper, start, end))

    hits = 0
    for case in cases:
        lower, upper, start, end = case
        mips_status, mips_point, _ = run_mips(image, lower, upper, start, end)
        native_status, native = native_box(dll, lower, upper, start, end)
        check(mips_status == (native_status == 1), f"status mismatch: {case}")
        if native_status == 1:
            hits += 1
            native_point = native[2:5]
            check(tuple(bits(x) for x in mips_point) ==
                  tuple(bits(x) for x in native_point),
                  f"clipped point mismatch: {case} {mips_point} {native_point}")
    print(f"PASS local 002B1760 MIPS words versus geometry_segment_box: "
          f"{len(cases)} cases, {hits} clipped entries")


if __name__ == "__main__":
    main()
