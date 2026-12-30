"""Verify 002C0330 group-map generation including local 001440E0 floor."""
from math import floor
from random import Random
from struct import pack

from check_segment_box import ROOT, RETURN, Memory, bits, check, execute_words, f32


def run(invoke):
    mem = Memory((ROOT/"analysis/stage2.bin").read_bytes())
    counts = set()

    def case(bounds, scale, margin, segment):
        x0, x1, z0, z1 = bounds
        width = z1-z0+1
        expected = [2]
        def limits(axis, lo, hi):
            low, high = sorted((segment[axis], segment[axis+3]))
            first = floor(f32(f32(low-margin)*scale))
            last = floor(f32(f32(high+margin)*scale))
            return range(max(first,lo), min(last,hi)+1)
        for x in limits(0,x0,x1):
            for z in limits(2,z0,z1):
                expected.append(3+(x-x0)*width+z-z0)
        # 002C04B8 increments v1 before 04C4 masks it for sltiu < 75.
        expected = expected[:75]
        counts.add(len(expected))
        regs = [0]*32
        regs[4:7] = [0x1000,0x2000,0x200c]
        regs[29], regs[31] = 0x7ff000, RETURN
        for i, n in enumerate(bounds):
            mem.write(0x10c8+2*i, 2, n)
        mem.write(0x10d4, 4, bits(scale))
        mem.write(0x10d8, 4, bits(margin))
        for i, x in enumerate(segment):
            mem.write(0x2000+4*i, 4, bits(x))
        for i in range(77):
            mem.write(0x79f898+4*i, 4, 0xdeadbeef)
        execute_words(mem, regs, 0x2c0330, budget=4096)
        n = mem.read(0x79f894, 2)
        check(n == len(expected) and regs[29] == 0x7ff000, f"map count: {n} {expected} {segment}")
        check([mem.read(0x79f898+4*i,4) for i in range(n+1)] == expected+[0xdeadbeef],
              "map order or overrun")
        if invoke:
            packet = pack("<4h8f", *bounds,scale,margin,*segment)
            status, data = invoke("probe_groups", packet, b"\xcd"*300)
            check(status == n and data[1].raw == pack(f"<{n}I", *expected)+b"\xcd"*(300-4*n),
                  "native group mapping")

    rng = Random(0x2c0330)
    for end in (72,73,74,75):
        case((0,0,0,99), 1, 0, (0,0,0,0,1,end))
    for _ in range(256):
        x0,z0 = rng.randint(-10,1),rng.randint(-10,1)
        case((x0,x0+rng.randrange(16),z0,z0+rng.randrange(16)),
             rng.choice((0.125,0.5,1,2)),rng.choice((0,0.25,2)),
             tuple(rng.randint(-96,96)/4 for _ in range(6)))
    check({1,74,75} <= counts, "map coverage")
    if invoke:
        for bounds, scale, margin, x in (
                ((1,0,0,2),1,0,0), ((-128,127,-128,127),1,0,0),
                ((0,2,0,2),0,0,0), ((0,2,0,2),1,-1,0),
                ((0,2,0,2),1,0,float("nan")), ((0,2,0,2),1,0,1e30)):
            packet = pack("<4h8f", *bounds,scale,margin,x,0,0,1,1,1)
            status, data = invoke("probe_groups", packet, b"\xcd"*300)
            check(status == -1 and data[1].raw == b"\xcd"*300, "invalid map publication")
    print("PASS 260 group maps: local EE floor, signed bounds, row order and 75-entry cap")


if __name__ == "__main__":
    run(None)
