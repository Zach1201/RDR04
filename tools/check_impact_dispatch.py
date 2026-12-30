#!/usr/bin/env python3
"""Compare the local EE query tail and result transform with a fixture model."""

import argparse
from dataclasses import dataclass
from pathlib import Path
from struct import pack, pack_into, unpack_from


ROOT = Path(__file__).resolve().parents[1]
BASE = 0x100000
START, PUBLISH, TRANSFORM = 0x2BF52C, 0x472A70, 0x4728C0
NEXT_ITEM, NEXT_GROUP, RETURN = 0x2BF360, 0x2BF310, 0x0F0000
NOTIFY, FINISH, ALT_FINISH = 0x4C2170, 0x4BEEE0, 0x0F0300
MANAGER_TABLE = 0x5071C8
MANAGER, TABLE, ALT_TABLE = 0x1000, 0x2000, 0x3000
OUT, CURRENT, PRIOR, SP = 0x4000, 0x5000, 0x5100, 0x7000
SCRATCH = SP + 0x40
MASK64 = (1 << 64) - 1
SAVED_REGS = (*range(16, 24), 30, 31)
SAVED = tuple(0x89ABCDEF00000000 + reg for reg in SAVED_REGS[:-1]) + (RETURN,)

RANGES = (
    (START, 0x2BF5E0, "query.txt"),
    (PUBLISH, 0x472AA0, "scene-result-472a70.txt"),
    (0x472A30, 0x472A68, "scene-result-472a30.txt"),
    (0x4729D8, 0x472A28, "scene-result-4729d8.txt"),
    (TRANSFORM, 0x4729D0, None),
    (NOTIFY, NOTIFY + 4, None),
    (FINISH, FINISH + 4, None),
)

# Six vector components, two opaque float words, two halfwords and two bytes.
SCRATCH_PAYLOAD = pack("<6f2I2H2B", 2, -3, 5, 7, 11, -13,
                       0x80000000, 0x3E800000, 0x8123, 0xFEDC, 0xA5, 0xE7)
PRIOR_PAYLOAD = pack("<8f2H2B", -1, 4, 3, 2, -5, 6, 0.5, 0.125, 9, 17, 43, 61)
CURRENT_MATRIX = ((0, 2, -1), (-3, 1, 4), (5, -2, 0), (17, -19, 23))
PRIOR_MATRIX = ((-1, 0, 0), (0, 0, 2), (0, 3, 0), (-7, 11, -13))
MATRICES = {CURRENT: CURRENT_MATRIX, PRIOR: PRIOR_MATRIX}


@dataclass(frozen=True)
class Case:
    name: str
    candidate: int = 1
    prior: int = 0
    index: int = 2
    count: int = 3
    group: int = 3
    notify_word: int | None = None
    finish_word: int | None = None
    swap_table: bool = False


def load_words(image_path):
    words = {}
    with image_path.open("rb") as image:
        for slot, target in ((0x110, 0x2C0330), (0x10C, NOTIFY), (0xB8, FINISH)):
            image.seek(MANAGER_TABLE + slot - BASE)
            if image.read(4) != pack("<I", target):
                raise ValueError(f"manager slot +{slot:X} differs")
        for start, end, filename in RANGES:
            listing = {}
            if filename:
                lines = (ROOT / "analysis" / filename).read_text(encoding="utf-8-sig").splitlines()
                listing = {
                    int(line[:8], 16): int(line[10:18], 16)
                    for line in lines
                    if len(line) >= 18 and line[8] == ":"
                }
            size = end + 4 - start
            image.seek(start - BASE)
            code = image.read(size)
            if len(code) != size:
                raise ValueError(f"{image_path}: short read at {start:08X}")
            for pc in range(start, end + 4, 4):
                word = unpack_from("<I", code, pc - start)[0]
                if filename and listing.get(pc) != word:
                    raise ValueError(f"{filename}: listing does not match image at {pc:08X}")
                words[pc] = word
    for pc, delay in ((NOTIFY, 0), (FINISH, 0xA0800010)):
        if (words[pc], words[pc+4]) != (0x03E00008, delay):
            raise ValueError(f"unexpected callback at {pc:08X}")
    return words


def initial_memory(case):
    ram = bytearray(0x8000)
    ram[MANAGER+15:MANAGER+18] = b"\xAB\xCD\xEF"
    pack_into("<I", ram, MANAGER + 0x84, TABLE)
    pack_into("<I", ram, TABLE + 0x10C, NOTIFY)
    pack_into("<I", ram, TABLE + 0xB8, FINISH)
    pack_into("<I", ram, ALT_TABLE + 0xB8, ALT_FINISH)
    pack_into("<I", ram, SP + 0xA0, OUT)
    pack_into("<II10Q", ram, SP + 0xA8, case.count, case.group + 1, *SAVED)
    ram[OUT - 4:OUT + 48] = b"\xCD" * 52
    pack_into("<I", ram, OUT, case.prior)
    ram[OUT + 4:OUT + 42] = PRIOR_PAYLOAD
    ram[SCRATCH + 4:SCRATCH + 42] = SCRATCH_PAYLOAD
    for obj, columns in MATRICES.items():
        pack_into("<12f", ram, obj + 0x10, *(v for column in columns for v in column))
    return ram


def signed(value, width):
    sign = 1 << (width - 1)
    return (value ^ sign) - sign


def dispatch(words, case):
    """Execute only the whitelisted words; trap external calls after their delay slots."""
    ram = initial_memory(case)
    r = [0] * 32
    f = [b"\0" * 4] * 32
    r[2], r[16:21], r[29] = case.candidate, [CURRENT, case.index, MANAGER,
                                            case.group, SCRATCH], SP
    pc, next_pc = START, START + 4
    calls = []
    for _ in range(192):
        if pc in (NEXT_ITEM, NEXT_GROUP, RETURN):
            registers = (tuple(r[i] for i in SAVED_REGS) if pc == RETURN else
                         (r[17], r[19], r[4]))
            return (pc, r[29], registers, r[2], tuple(calls), bytes(ram[OUT - 4:OUT + 48]),
                    bytes(ram[MANAGER+15:MANAGER+18]))

        if pc in (PUBLISH, TRANSFORM, NOTIFY, FINISH, ALT_FINISH):
            argc = {PUBLISH: 3, TRANSFORM: 2, NOTIFY: 4, FINISH: 1, ALT_FINISH: 1}[pc]
            calls.append((pc, r[31], tuple(r[4:4 + argc]), bytes(ram[OUT:OUT + 42])))
            mock_notify = pc == NOTIFY and (case.notify_word is not None or case.swap_table)
            mock_finish = pc == ALT_FINISH or (pc == FINISH and case.finish_word is not None)
            if mock_notify:
                if case.notify_word is not None:
                    pack_into("<I", ram, OUT, case.notify_word)
                if case.swap_table:
                    pack_into("<I", ram, MANAGER + 0x84, ALT_TABLE)
                r[2] = 0x1357
            elif mock_finish:
                if case.finish_word is not None:
                    pack_into("<I", ram, OUT, case.finish_word)
                r[2] = 0x2468
            if mock_notify or mock_finish:
                pc, next_pc = r[31], r[31] + 4
                continue

        if pc not in words:
            raise ValueError(f"out-of-slice PC {pc:08X}")
        w = words[pc]
        op, rs, rt, rd = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
        fn, fd = w & 63, (w >> 6) & 31
        imm = signed(w & 0xFFFF, 16)
        addr = (r[rs] + imm) & MASK64
        target = next_pc + 4

        if w == 0:
            pass
        elif op == 0 and fn == 0x2D:  # daddu
            r[rd] = (r[rs] + r[rt]) & MASK64
        elif op == 0 and fn == 0x2A:  # slt
            r[rd] = int(signed(r[rs], 64) < signed(r[rt], 64))
        elif op == 0 and fn == 0x2B:  # sltu
            r[rd] = int(r[rs] < r[rt])
        elif op == 0 and fn in (8, 9):  # jr / jalr
            target = r[rs]
            if fn == 9:
                r[rd] = pc + 8
        elif op == 3:  # jal
            target = ((pc + 4) & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
            r[31] = pc + 8
        elif op in (4, 5):  # beq / bne
            if (r[rs] == r[rt]) == (op == 4):
                target = pc + 4 + 4 * imm
        elif op == 9:  # addiu
            r[rt] = signed(addr & 0xFFFFFFFF, 32) & MASK64
        elif op == 10:  # slti
            r[rt] = int(signed(r[rs], 64) < imm)
        elif op == 17 and rs == 16 and fn in (0, 2):  # add.s / mul.s
            lhs, rhs = unpack_from("<f", f[rd])[0], unpack_from("<f", f[rt])[0]
            f[fd] = pack("<f", lhs + rhs if fn == 0 else lhs * rhs)
        elif op in (35, 36, 37, 40, 41, 43, 49, 55, 57, 63):
            width = {35: 4, 36: 1, 37: 2, 40: 1, 41: 2, 43: 4,
                     49: 4, 55: 8, 57: 4, 63: 8}[op]
            if addr % width or addr + width > len(ram):
                raise ValueError(f"{pc:08X}: invalid data address {addr:X}")
            if op in (40, 41, 43, 57, 63):
                if not (OUT <= addr <= OUT + 42 - width or SP - 48 <= addr <= SP - width
                        or (pc == FINISH+4 and addr == MANAGER+16 and width == 1)):
                    raise ValueError(f"{pc:08X}: unexpected store at {addr:X}")
                data = f[rt] if op == 57 else (
                    r[rt] & ((1 << (width * 8)) - 1)
                ).to_bytes(width, "little")
                ram[addr:addr + width] = data
            elif op == 49:
                f[rt] = bytes(ram[addr:addr + 4])
            else:
                r[rt] = int.from_bytes(ram[addr:addr + width], "little", signed=op == 35) & MASK64
        else:
            raise ValueError(f"{pc:08X}: unexpected instruction {w:08X}")

        r[0] = 0
        pc, next_pc = next_pc, target
    raise ValueError(f"instruction budget exhausted at {pc:08X}")


def reference(case):
    """Model the observable contract, independent of instruction decoding."""
    out = bytearray(pack("<I", case.prior) + PRIOR_PAYLOAD)
    cleared = False
    calls = []
    if case.candidate:
        calls.append((PUBLISH, 0x2BF540, (OUT, SCRATCH, CURRENT), bytes(out)))
        out[:] = pack("<I", CURRENT) + SCRATCH_PAYLOAD
        calls.append((NOTIFY, 0x2BF55C, (MANAGER, case.group, case.index, 0), bytes(out)))
        if case.notify_word is not None:
            pack_into("<I", out, 0, case.notify_word)

    next_index = case.index + 1
    if next_index < case.count:
        stop, stack, registers, result = NEXT_ITEM, SP, (next_index, case.group, MANAGER), 1
    elif case.group < 3:
        stop, stack, registers, result = NEXT_GROUP, SP, (next_index, case.group + 1, MANAGER), 1
    else:
        obj = unpack_from("<I", out)[0]
        if obj:
            calls.append((TRANSFORM, 0x2BF598, (OUT, obj + 0x10), bytes(out)))
            columns = MATRICES[obj]
            for offset, translation in ((4, columns[3]), (16, (0, 0, 0))):
                vector = unpack_from("<3f", out, offset)
                transformed = [sum(x * a for x, a in zip(vector, row)) + delta
                               for row, delta in zip(zip(*columns[:3]), translation)]
                pack_into("<3f", out, offset, *transformed)
        finish = ALT_FINISH if case.candidate and case.swap_table else FINISH
        cleared = finish == FINISH and case.finish_word is None
        calls.append((finish, 0x2BF5A8, (MANAGER,), bytes(out)))
        if case.finish_word is not None:
            pack_into("<I", out, 0, case.finish_word)
        stop, stack, registers, result = RETURN, SP + 0x100, SAVED, int(any(out[:4]))

    return (stop, stack, registers, result, tuple(calls), b"\xCD" * 4 + out + b"\xCD" * 6,
            b"\xAB\x00\xEF" if cleared else b"\xAB\xCD\xEF")


def native_transform(invoke):
    words=load_words(ROOT/"analysis"/"stage2.bin")
    for case in (Case("published"), Case("prior",candidate=0,prior=PRIOR)):
        calls=dispatch(words,case)[4]
        _,_,(_,matrix),before=next(call for call in calls if call[0]==TRANSFORM)
        after=calls[-1][3]
        pose=pack("<12f",*(x for row in MATRICES[matrix-16] for x in row))
        tail=b"\x8a\x19"
        result,data=invoke("probe_result_transform",before+tail,pose)
        if result!=1 or [v.raw for v in data]!=[after+tail,pose]:
            raise AssertionError(f"native result transform: {case.name}")
    for invalid in (float("inf"),float("nan"),3.4e38):
        pose=pack("<12f",*([invalid]*12))
        result,data=invoke("probe_result_transform",before+tail,pose)
        if result!=-1 or [v.raw for v in data]!=[before+tail,pose]:
            raise AssertionError("non-atomic transform rejection")
    print("PASS 004728C0: EE/Windows/ARM64 prior and current transforms; three atomic errors")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage2", nargs="?", type=Path, default=ROOT / "analysis" / "stage2.bin")
    words = load_words(parser.parse_args().stage2)
    cases = (
        Case("miss with empty output", candidate=0),
        Case("miss retains and transforms prior output", candidate=0, prior=PRIOR),
        Case("accept publishes and transforms output"),
        Case("nonzero candidate replaces prior output", candidate=0x80000000, prior=PRIOR),
        Case("notify clears output before transform", notify_word=0),
        Case("notify redirects transform and changes finish slot", notify_word=PRIOR, swap_table=True),
        Case("finish clears transformed output", finish_word=0),
        Case("finish makes empty output nonzero", candidate=0, finish_word=0x80000000),
        Case("accept continues to next item", index=1),
        Case("miss continues to next item", candidate=0, prior=PRIOR, index=1),
        Case("accept continues to next group", group=2),
        Case("miss continues to next group", candidate=0, prior=PRIOR, group=2),
    )
    labels = ("stop PC", "SP", "registers", "v0", "call trace", "output with guards", "manager +10")
    for case in cases:
        actual = dispatch(words, case)
        expected = reference(case)
        for label, got, want in zip(labels, actual, expected):
            if got != want:
                raise SystemExit(f"FAIL {case.name} ({label}):\n  actual: {got!r}\n  expected: {want!r}")
    print(f"PASS: {len(cases)} post-publication cases against {len(words)} local EE words")


if __name__ == "__main__":
    main()
