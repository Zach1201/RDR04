"""Differentially run the local 002B1760 words against geometry_segment_box.

The MIPS side is the real helper extracted from the local stage-2 image.
Execute its table initializer too. Check the clipped point and, when invoked
through the cross-target bridge, the entering plane direction written to a3.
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

    # Execute the local constructor wrapper and guarded table initializer.
    init = [0]*32
    init[29],init[31] = 0x7ff000,RETURN
    execute_words(mem,init,0x2b2178)
    table = ((1, 0, 0), (-1, 0, 0), (0, 1, 0),
             (0, -1, 0), (0, 0, 1), (0, 0, -1))
    for index, vector in enumerate(table):
        check(mem.floats(TABLE+index*12,3) == vector, "entry direction initialization")

    r = [0] * 32
    r[4], r[5], r[6], r[7], r[29], r[31] = (
        box, segment, point, direction, 0x7FF000, RETURN
    )
    execute_words(mem, r, START)
    return bool(r[2]), mem.floats(point, 3), mem.floats(direction, 3)


def packed_transform(mem, r):
    """Fixed 00283E28..00283E9C block only; model packed VU lanes with f32 rounds."""
    words = (0x27bdfff0,0x24840020,0x78880000,0x04980000,0x78890010,0xd8a50000,
             0xd8a60010,0x71284ee8,0xd8a70020,0x48a92000,0x4b050243,0x4b060282,
             0x4bcb3b3d,0x4a860240,0x4a860283,0x4a460241,0x4a470280,0x4bc059bf,
             0x4bc428bc,0x4bc448bd,0x4bc4520a,0xfba80000,0xc7a10000,0xc7a20004,
             0xc7a00008,0xe4c10000,0xe4c00008,0xe4c20004,0x03e00008,0x27bd0010)
    check(all(mem.read(0x283e28+4*i,4)==word for i,word in enumerate(words)), "transform changed")
    r[4] += 32
    check(not (r[5] & 15 or r[4] & 3), "transform alignment")
    # LQ pair and QFSRV assemble an unaligned point. LQC2 reads three packed rows.
    base = r[4] & ~15
    pair = mem.read(base,32) >> (8*(r[4]-base))
    point = [value(pair >> (32*i)) for i in range(3)]
    a,b,c = (mem.floats(r[5]+16*i,4) for i in range(3))
    basis = (a[:3], (a[3],b[0],b[1]), (b[2],b[3],c[0]))
    for i, trans in enumerate(c[1:]):
        v = trans
        for row, scale in zip(basis, point):
            v = f32(v+f32(row[i]*scale))
        mem.write(r[29]-16+4*i,4,bits(v))
        mem.write(r[6]+4*i,4,bits(v))


def execute_words(mem, r, entry, stops=(RETURN,), *, f12=0.0, budget=1000):
    """Bounded low-address geometry fixtures, not a general EE emulator."""
    f = [0.0] * 32
    f[12] = f32(f12)
    acc = None
    cond = False
    pc, nxt = entry, entry + 4
    trace = []
    for _ in range(budget):
        if pc in stops:
            return trace + [pc]
        trace.append(pc)
        if pc == 0x283e28:
            packed_transform(mem,r)
            pc,nxt = r[31],r[31]+4
            continue
        word = mem.read(pc, 4)
        op = word >> 26
        rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        imm = word & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        jump = None

        if op == 0:
            fn = word & 63
            shift = (word >> 6) & 31
            if fn == 0x00:
                r[rd] = (r[rt] << shift) & MASK
            elif fn == 0x02:
                r[rd] = (r[rt] & MASK) >> shift
            elif fn == 3:
                r[rd] = (signed(r[rt]) >> shift) & MASK
            elif fn == 4:                   # sllv
                r[rd] = (r[rt] << (r[rs]&31)) & MASK
            elif fn == 0x24:
                r[rd] = r[rs] & r[rt]
            elif fn == 0x25:
                r[rd] = r[rs] | r[rt]
            elif fn == 0x26:
                r[rd] = r[rs] ^ r[rt]
            elif fn == 0x2b:
                r[rd] = int(r[rs] < r[rt])
            elif fn == 9:
                jump = r[rs]
                r[rd] = pc+8
            elif fn in (0x21, 0x2D):       # addu / daddu
                r[rd] = (r[rs] + r[rt]) & MASK
            elif fn == 0x23:
                r[rd] = (r[rs] - r[rt]) & MASK
            elif fn == 0x2a:
                r[rd] = int(signed(r[rs]) < signed(r[rt]))
            elif fn in (10, 11):           # movz / movn
                if bool(r[rt]) == (fn == 11):
                    r[rd] = r[rs]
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
        elif op == 3:                       # jal
            r[31] = pc + 8
            jump = ((pc + 4) & 0xf0000000) | ((word & 0x3ffffff) << 2)
        elif op in (4, 5, 20, 21):          # beq / bne / beql / bnel
            taken = (r[rs] == r[rt]) == (op in (4, 20))
            if taken:
                jump = nxt + 4 * simm
            elif op >= 20:
                nxt += 4
        elif op == 8 or op == 9:            # addi / addiu
            r[rt] = (r[rs] + simm) & MASK
        elif op == 10:                      # slti
            r[rt] = int(signed(r[rs]) < simm)
        elif op == 11:
            r[rt] = int((r[rs] & MASK) < (simm & MASK))
        elif op == 12:
            r[rt] = r[rs] & imm
        elif op == 13:
            r[rt] = r[rs] | imm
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
            elif fmt == 20 and fn == 0x20:  # cvt.s.w
                f[fd] = f32(signed(bits(f[fs])))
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
                elif fn == 0x07:
                    f[fd] = -f[fs]
                elif fn == 0x1A:           # mula.s
                    acc = f32(f[fs]*f[ft])
                elif fn in (0x1C, 0x1E) and acc is not None:
                    # Separate float32 rounds; exact on the bounded integer corpus.
                    result = f32(acc + f32(f[fs]*f[ft]))
                    if fn == 0x1E:         # madda.s
                        acc = result
                    else:                  # madd.s
                        f[fd] = result
                elif fn == 0x24:           # cvt.w.s; bounded grid fixtures
                    f[fd] = value(int(f[fs]))
                elif fn == 0x28:
                    f[fd] = max(f[fs], f[ft])
                elif fn == 0x29:
                    f[fd] = min(f[fs], f[ft])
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
        elif op == 33:                      # lh
            r[rt] = ((mem.read((r[rs]+simm) & MASK, 2) ^ 32768)-32768) & MASK
        elif op == 40:
            mem.write((r[rs]+simm) & MASK, 1, r[rt])
        elif op == 41:
            mem.write((r[rs]+simm) & MASK, 2, r[rt])
        elif op == 36:                      # lbu
            r[rt] = mem.read((r[rs]+simm) & MASK, 1)
        elif op == 37:                      # lhu
            r[rt] = mem.read((r[rs] + simm) & MASK, 2)
        elif op in (35, 55):                # lw / ld (fixture addresses below 2^31)
            r[rt] = mem.read((r[rs] + simm) & MASK, 4 if op == 35 else 8)
        elif op in (43, 63):                # sw / sd
            mem.write((r[rs] + simm) & MASK, 4 if op == 43 else 8, r[rt])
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
    raise ValueError(f"{entry:08x} instruction budget, last PCs: {trace[-8:]}")


def native_box(dll, lower, upper, start, end):
    packet = struct.pack("<12f", *(lower + upper + start + end))
    arg = ctypes.create_string_buffer(packet, len(packet))
    out = ctypes.create_string_buffer(b"\xA5" * 20, 20)
    status = dll.probe_box(arg, out)
    return status, struct.unpack("<5f", out.raw)


def main(invoke=None):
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
    for x in (-2,0,2):
        for y in (-2,0,2):
            for z in (-2,0,2):
                if x or y or z:
                    cases.append(((-1,)*3,(1,)*3,(x,y,z),(0,)*3))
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
        mips_status, mips_point, direction = run_mips(image, lower, upper, start, end)
        if invoke:
            packet = struct.pack("<12f",*lower,*upper,*start,*end)
            sentinel = b"\xcd"*32
            status,data = invoke("probe_entry",packet,sentinel)
            check(status == int(mips_status) and data[0].raw == packet, "entry status")
            check(data[1].raw[8:] == struct.pack("<6f",*mips_point,*direction)
                  if status else data[1].raw == sentinel, f"entry point/direction {case}")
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
