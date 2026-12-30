"""Execute local 002B1D88, inclusion and child-selection words on synthetic boxes."""
from itertools import product

from check_segment_box import ROOT, RETURN, Memory, bits, check, execute_words, f32


def joined_cases(mem, put, compare=None):
    """Run a single caller iteration with real callees and a two-level fixture."""
    root, children, owner, segment, sp = 0x1000, 0x3000, 0x4000, 0x5000, 0x7ff000
    loop, exit_pc = 0x2acc70, 0x2aceb8
    put(root, (-2,)*3 + (2,)*3)
    mem.write(root+24, 4, children)
    mem.write(owner+124, 4, root)
    # Start on the low side of all splits, travelling along X.
    put(sp+32, (-1, -1, -1))
    for flag in (0, 1):
        for outcome in ("inside", "outside", "current", "previous", "continue"):
            # A zero X delta keeps the point in the same child. For that
            # synthetic repeat case the endpoint is deliberately independent.
            dx = {"inside": 0.5, "outside": -2, "current": 0}.get(outcome, 2)
            put(sp, (dx, 0, 0))
            put(sp+16, (1/dx if dx else 0, 0, 0))
            put(segment+16, (dx-1 if dx else 1, -1, -1))
            put(children, (-2,)*3 + (0,)*3)
            previous = children+32 if outcome == "previous" else 0
            mem.write(sp+132, 4, previous)
            mem.write(sp+136, 4, flag)
            r = [0]*32
            r[17], r[20], r[21], r[29] = children, owner, segment, sp
            trace = execute_words(mem, r, 0x2ace54, (loop, exit_pc))
            check((0x2b1d88 in trace) == (outcome != "inside"), outcome+" helper gate")
            check(trace[-1] == (loop if outcome == "continue" else exit_pc), outcome+" stop")
            check(r[2] == (flag if outcome in ("inside", "outside") else 0), outcome+" flag")
            candidate = {"inside": 0, "outside": 0, "current": children}.get(outcome, children+32)
            check((r[17], r[16], r[29]) == (candidate, previous, sp), outcome+" registers")
            check(mem.read(sp+132, 4) == children and mem.read(sp+136, 4) == flag, outcome+" slots")
            if compare:
                compare(dx,previous,flag,r[2],trace[-1]==loop)
    print("PASS 10 synthetic caller iterations with actual inclusion, traversal and selection words")


def main(compare=None, step=None):
    mem = Memory((ROOT / "analysis/stage2.bin").read_bytes())
    root, node, children, sp = 0x1000, 0x2000, 0x3000, 0x7ff000
    check(mem.floats(0x4f7ee0, 1) == (0.5,), "unexpected stage-2 bias constant")
    counts = [0, 0]
    axes = set()
    leaves = set()

    def put(address, values):
        for i, x in enumerate(values):
            mem.write(address + 4*i, 4, bits(x))

    def case(delta, point, extent):
        put(root, (-extent,)*3 + (extent,)*3)
        mem.write(root+24, 4, children)
        put(node, (-1,)*3 + (1,)*3)
        inv = tuple(f32(1/d) if d else 12345.0 for d in delta)
        for offset, values in ((0, delta), (16, inv), (32, point)):
            put(sp+offset, values)
        put(sp-80, (99,)*3)
        r = [0]*32
        r[4:9] = [root, node, sp, sp+16, sp+32]
        r[16], r[29], r[31] = 0x1234, sp, RETURN
        trace = execute_words(mem, r, 0x2b1d88)
        label = f"{delta=} {point=} {extent=}"
        check((r[16], r[29], r[31]) == (0x1234, sp, RETURN), "restore "+label)

        times = [f32(f32((1 if d > 0 else -1)-p)*v) if d else 2.0
                 for d, p, v in zip(delta, point, inv)]
        # Strict comparisons favor Y, then Z, then X on equal minima.
        axis = min((1, 2, 0), key=times.__getitem__)
        axes.add(axis)
        expected = [f32(p+f32(d*times[axis])) for d, p in zip(delta, point)]
        expected[axis] = f32(expected[axis]+(0.25 if delta[axis] >= 0 else -0.25))
        actual = mem.floats(sp-80, 3)
        check(list(map(bits, actual)) == list(map(bits, expected)), f"{label} {actual=} {expected=}")
        inside = all(abs(x) <= extent for x in expected)
        check(0x2b1438 in trace and (0x2b1ce0 in trace) == inside, "call path "+label)
        index = sum(1 << i for i, x in enumerate(expected) if x > 0)
        check(r[2] == (children+32*index if inside else 0), "result "+label)
        if compare:
            compare(delta, inv, point, extent, actual, r[2])
        counts[inside] += 1
        if inside:
            leaves.add(index)

    for delta in product((-3, -1, 0, 1, 3), repeat=3):
        for point in ((0, 0, 0), (0.25, -0.5, 0.125)):
            for extent in (1, 1.25, 2):
                case(delta, point, extent)
    check(len(axes) == 3 and len(leaves) == 8 and all(counts), "coverage")
    print(f"PASS 002B1D88 synthetic MIPS: {sum(counts)} cases, {counts[0]} zero, "
          f"{counts[1]} child, all axes and octants")
    joined_cases(mem, put, step)


if __name__ == "__main__":
    main()
