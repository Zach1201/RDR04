"""Execute one traversal caller iteration from stage2.bin, stubbing both callees."""
from pathlib import Path
from struct import unpack_from


START, EXIT, LOOP = 0x2ACE54, 0x2ACEB8, 0x2ACC70
INSIDE, WALK = 0x2B1438, 0x2B1D88
SP, OWNER, SEGMENT, ROOT = 0x700000, 0x410000, 0x420000, 0x430000
PREVIOUS, CURRENT, NEXT = 0x510000, 0x520000, 0x530000
SAVED = 0x123456789ABCDEF


def run(code, flag, candidate, previous):
    # None selects the inclusion shortcut; zero is a real walker return.
    r = [0] * 32
    r[17], r[20], r[21], r[29] = CURRENT, OWNER, SEGMENT, SP
    mem = {SP + 132: previous, SP + 136: flag, SP + 192: SAVED}
    if candidate is not None:  # an annulled beql slot must not read this
        mem[OWNER + 124] = ROOT
    calls = []
    pc, pending = START, None
    for _ in range(32):
        if pc in (LOOP, EXIT + 4):
            return (pc, r[2], r[3], r[16], r[17], mem[SP + 132], mem[SP + 136], calls)
        if pc in (INSIDE, WALK):
            calls.append((pc, *r[4:6 if pc == INSIDE else 9]))
            r[2] = int(candidate is None) if pc == INSIDE else candidate
            pc = r[31]
            continue
        if not START <= pc <= EXIT:
            raise AssertionError(f"unexpected PC {pc:08X}")
        w = unpack_from("<I", code, pc - START)[0]
        op, rs, rt, rd = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        imm = (w & 65535) - ((w & 32768) << 1)
        addr = r[rs] + imm
        after, pending = pending if pending is not None else pc + 4, None
        # All fixture pointers and addends fit in positive signed words.
        if op == 0 and w & 63 == 0x2D:  # daddu
            r[rd] = r[rs] + r[rt]
        elif op == 9:  # addiu
            r[rt] = addr
        elif op == 15:  # lui
            r[rt] = imm << 16
        elif op in (35, 55):  # lw / ld
            r[rt] = mem[addr] & (0xFFFFFFFF if op == 35 else 0xFFFFFFFFFFFFFFFF)
        elif op == 43:  # sw
            mem[addr] = r[rt] & 0xFFFFFFFF
        elif op == 3:  # jal
            r[31], pending = pc + 8, (w & 0x3FFFFFF) << 2
        elif op in (4, 5, 20):  # beq / bne / beql
            if (r[rs] == r[rt]) != (op == 5):
                pending = pc + 4 + 4 * imm
            elif op == 20:
                after = pc + 8
        else:
            raise AssertionError(f"{pc:08X}: unexpected instruction {w:08X}")
        r[0], pc = 0, after
    raise AssertionError("instruction budget exceeded")


def main():
    with (Path(__file__).resolve().parents[1] / "analysis/stage2.bin").open("rb") as f:
        f.seek(START - 0x100000)
        code = f.read(EXIT + 4 - START)
    for flag in (0, 1):
        # candidate, initial previous, stop PC, v0, v1, s0, s1
        cases = [
            (None, PREVIOUS, EXIT + 4, flag, CURRENT, SAVED, 0),
            (0, PREVIOUS, EXIT + 4, flag, CURRENT, SAVED, 0),
            (0, 0, EXIT + 4, flag, CURRENT, SAVED, 0),
            (CURRENT, PREVIOUS, EXIT + 4, 0, CURRENT, SAVED, CURRENT),
            (PREVIOUS, PREVIOUS, EXIT + 4, 0, CURRENT, SAVED, PREVIOUS),
            (NEXT, PREVIOUS, LOOP, 0, 0x4F0000, PREVIOUS, NEXT),
        ]
        for candidate, prev, pc, v0, v1, s0, s1 in cases:
            calls = [(INSIDE, CURRENT, SEGMENT + 16)]
            if candidate is not None:
                calls.append((WALK, ROOT, CURRENT, SP, SP + 16, SP + 32))
            expected = (pc, v0, v1, s0, s1, CURRENT, flag, calls)
            actual = run(code, flag, candidate, prev)
            if actual != expected:
                raise AssertionError((flag, candidate, prev, actual, expected))
    print(f"Traversal caller: {2 * len(cases)} cases passed")


if __name__ == "__main__":
    main()
