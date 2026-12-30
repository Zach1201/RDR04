"""Compare the pre-face gate to an endpoint test and optionally the C fixtures."""
from itertools import product

from check_segment_box import ROOT, Memory, bits, check, execute_words


def run(compare=None):
    mem = Memory((ROOT / "analysis/stage2.bin").read_bytes())
    node, table, segment = 0x1000, 0x2000, 0x3000
    for i, x in enumerate((0, 0, 0, 1, 1, 1)):
        mem.write(table+4*i, 4, bits(x))
    mem.write(node+28, 4, table)
    mem.write(table+24, 2, 1)
    mem.write(table+26, 2, 7)
    counts = [0, 0]

    def case(start, end):
        for i, x in enumerate(start+end):
            mem.write(segment+4+4*i, 4, bits(x))
        regs = [0]*32
        regs[17], regs[21] = node, segment
        trace = execute_words(mem, regs, 0x2acc8c, (0x2acd44, 0x2ace34))
        passed = trace[-1] == 0x2acd44
        check(passed == all(max(a,b) >= 0 and min(a,b) <= 1 for a,b in zip(start,end)),
              f"endpoint rule disagrees with MIPS {start=} {end=}")
        if compare:
            compare((0,)*3, (1,)*3, start, end, [7], [7] if passed else 0)
        counts[passed] += 1

    # Guard the annulled upper-bound load at 002ACCD4 and a disjoint
    # pair of slab intervals that still passes the guest's coarse gate.
    case((-1,.5,.5), (.5,.5,.5))
    case((-1,3,.5), (3,0,.5))
    for x, y, u, v in product((-1, 0, .5, 1, 2), repeat=4):
        case((x,y,.5), (u,v,.5))
    for z, w in product((-1, 0, .5, 1, 2), repeat=2):
        case((.5,.5,z), (.5,.5,w))
    print(f"PASS 002ACC8C leaf gate: {sum(counts)} cases, {counts[1]} eligible, {counts[0]} skipped")


if __name__ == "__main__":
    run()
