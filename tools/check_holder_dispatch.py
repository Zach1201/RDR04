#!/usr/bin/env python3
"""Compare holder-method words from local stage2.bin with a fixture model.

Enter 002B7030 or 002B71F8 directly. Evaluate only their holder-local paths;
observe and stub the two body methods. The outer caller is unknown.
"""

import argparse
from dataclasses import dataclass
from itertools import zip_longest
from pathlib import Path
from struct import pack, unpack, unpack_from


ROOT = Path(__file__).resolve().parents[1]
BASE = 0x100000
HOLDER, PUBLISH, TIMED, PREPARE = 0x2B7030, 0x2B7060, 0x2B71F8, 0x2B7298
RANGES = ((HOLDER, 0x2B7058), (PUBLISH, 0x2B71F4),
          (TIMED, 0x2B724C), (PREPARE, 0x2B73A8))
PREP_BODY, STEP_BODY = 0x3EEA88, 0x3EDD08
ALT_PREP, ALT_STEP = 0xF0010, 0xF0020
BODY_TABLE, DT = 0x50C868, 0x4F7DF0
RETURN, S0 = 0xF0000, 0x1234567887654321
H, BODY, OTHER = 0x1000, 0x2000, 0x3000
POSE, OTHER_POSE, SHAPE, ALT_TABLE, SP = 0x4000, 0x5000, 0x6000, 0x7000, 0x8000
MASK64 = (1 << 64) - 1
POSE_A = pack("<12f", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12)
POSE_B = pack("<12f", 2, -3, 5, -7, 11, 13, 17, -19, 23, 29, 31, -37)
POSE_STEP = pack("<12f", 3, 2, -1, 7, -5, 11, 17, 13, -19, 23, 29, 31)
# Raw float words (including negative zero and a NaN payload) are only copied.
VELOCITY = pack("<6I", 0x3F800000, 0x80000000, 0x7FC01234, 4, 5, 6)


@dataclass(frozen=True)
class Case:
    name: str
    ready: int = 0
    body: int = BODY
    pose: int = POSE
    shape: int = 0
    prepare_writes: tuple = ()
    timed_writes: tuple = ()
    entry: int = HOLDER


def load_image(path):
    with path.open("rb") as image:
        def read(address, size):
            image.seek(address - BASE)
            data = image.read(size)
            if len(data) != size:
                raise ValueError(f"{path}: short read at {address:08X}")
            return data

        words = {}
        for start, end in RANGES:
            data = read(start, end - start + 4)
            words.update((pc, unpack_from("<I", data, pc - start)[0])
                         for pc in range(start, end + 4, 4))
        for slot, expected in ((0x507514, HOLDER), (0x5071A4, HOLDER),
                               (BODY_TABLE + 0x28, PREP_BODY), (BODY_TABLE + 0x20, STEP_BODY)):
            if read(slot, 4) != pack("<I", expected):
                raise ValueError(f"unexpected method pointer at {slot:08X}")
        return words, read(DT, 4), read(BODY_TABLE + 0x20, 12)


class Fixture:
    def __init__(self, case, dt, body_slots):
        self.case = case
        self.dt = dt
        self.image_data = {DT: dt, BODY_TABLE + 0x20: body_slots}
        self.ram = bytearray(b"\xA5" * SP)
        self.trace = []
        for address, data in (
            (H + 8, pack("<III", case.shape, case.body, case.pose)),
            (H + 0x8A, bytes([case.ready])),
            (BODY + 0x40, VELOCITY), (OTHER + 0x40, VELOCITY[::-1]),
            (BODY + 0x60, POSE_A), (OTHER + 0x60, POSE_B),
            (BODY + 0x1AC, pack("<I", BODY_TABLE)),
            (OTHER + 0x1AC, pack("<I", ALT_TABLE)),
            (ALT_TABLE + 0x20, pack("<III", ALT_STEP, 0, ALT_PREP)),
            (POSE, POSE_B), (OTHER_POSE, POSE_A),
            (SHAPE + 7, b"\x80"), (SHAPE + 0x2C, pack("<3f", 2, -3, 5)),
            (SHAPE + 0x107, b"\0"),
        ):
            self.ram[address:address + len(data)] = data

    def read(self, address, width):
        for start, data in self.image_data.items():
            if start <= address <= start + len(data) - width:
                offset = address - start
                return data[offset:offset + width]
        if not 0x1000 <= address <= SP - width:
            raise ValueError(f"read outside fixture at {address:08X}")
        return bytes(self.ram[address:address + width])

    def number(self, address, width=4):
        return int.from_bytes(self.read(address, width), "little")

    def store(self, address, data, source="word"):
        if not 0x1000 <= address <= SP - len(data):
            raise ValueError(f"store outside fixture at {address:08X}")
        self.ram[address:address + len(data)] = data
        if address < SP - 64:
            self.trace.append((source, address, data.hex()))

    def enter(self, pc, holder, link):
        self.trace.append(("enter", f"{pc:08X}", holder, f"{link:08X}"))

    def call(self, target, link, body, f12):
        timed = target in (STEP_BODY, ALT_STEP)
        self.trace.append(("call", f"{target:08X}", f"{link:08X}", body,
                           f12.hex() if timed else None, self.number(H + 0x8A, 1)))
        for address, data in self.case.timed_writes if timed else self.case.prepare_writes:
            self.store(address, data, "callback")

    def result(self):
        return self.trace, self.ram[:SP - 64]


def signed(value, width):
    sign = 1 << (width - 1)
    return (value ^ sign) - sign


def execute(words, fixture):
    """Evaluate the whitelisted words with EE delay slots and a fixed budget."""
    r, f = [0] * 32, [b"\0" * 4] * 32
    pc = fixture.case.entry
    next_pc = pc + 4
    r[4], r[16], r[29], r[31] = H, S0, SP, RETURN
    loads = {0x23: 4, 0x24: 1, 0x31: 4, 0x37: 8}
    stores = {0x28: 1, 0x2B: 4, 0x39: 4, 0x3F: 8}
    for _ in range(256):
        if pc == RETURN:
            if (r[16], r[29], r[31]) != (S0, SP, RETURN):
                raise ValueError("holder did not restore s0/sp/ra")
            return fixture.result()
        if pc in (HOLDER, TIMED, PREPARE, PUBLISH):
            fixture.enter(pc, r[4], r[31])
        if pc in (PREP_BODY, STEP_BODY, ALT_PREP, ALT_STEP):
            fixture.call(pc, r[31], r[4], f[12])
            # Arbitrary volatile values catch dependencies across a stub return.
            r[1:16], r[24:26] = [0xBAD00000 + i for i in range(1, 16)], [0xBAD00018, 0xBAD00019]
            f[:20] = [pack("<f", -123.0)] * 20
            pc, next_pc = r[31], r[31] + 4
            continue
        if pc not in words:
            raise ValueError(f"out-of-slice PC {pc:08X}")

        word = words[pc]
        op, rs, rt, rd = word >> 26, (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        fn, fd = word & 63, (word >> 6) & 31
        imm = signed(word & 0xFFFF, 16)
        addr = (r[rs] + imm) & MASK64
        target = next_pc + 4
        if word == 0:
            pass
        elif op == 0 and fn == 0x2D:  # daddu
            r[rd] = (r[rs] + r[rt]) & MASK64
        elif op == 0 and fn in (8, 9):  # jr / jalr
            target = r[rs]
            if fn == 9:
                r[rd] = pc + 8
        elif op == 3:  # jal
            target = ((pc + 4) & 0xF0000000) | ((word & 0x3FFFFFF) << 2)
            r[31] = pc + 8
        elif op in (4, 0x15):  # beq / bnel
            if (r[rs] == r[rt]) == (op == 4):
                target = pc + 4 + 4 * imm
            elif op == 0x15:
                pc, next_pc = pc + 8, pc + 12  # Annul the untaken likely delay slot.
                continue
        elif op == 9:  # addiu
            r[rt] = signed(addr & 0xFFFFFFFF, 32) & MASK64
        elif op == 0xF:  # lui
            r[rt] = (imm << 16) & MASK64
        elif op == 0x11 and rs == 16 and fn in (0, 2, 7):  # add.s / mul.s / neg.s
            if fn == 7:
                f[fd] = pack("<I", unpack("<I", f[rd])[0] ^ 0x80000000)
            else:
                left, right = unpack("<f", f[rd])[0], unpack("<f", f[rt])[0]
                f[fd] = pack("<f", left + right if fn == 0 else left * right)
        elif op in loads or op in stores:
            width = (loads if op in loads else stores)[op]
            if addr % width:
                raise ValueError(f"{pc:08X}: unaligned {width}-byte access at {addr:08X}")
            if op in loads:
                data = fixture.read(addr, width)
                if op == 0x31:
                    f[rt] = data
                else:
                    r[rt] = int.from_bytes(data, "little", signed=op == 0x23) & MASK64
            else:
                data = f[rt] if op == 0x39 else (r[rt] % (1 << (width * 8))).to_bytes(width, "little")
                fixture.store(addr, data)
        else:
            raise ValueError(f"{pc:08X}: unsupported word {word:08X}")
        r[0] = 0
        pc, next_pc = next_pc, target
    raise ValueError(f"instruction budget exhausted at {pc:08X}")


def reference(fixture):
    """Model the observable reads, writes and calls without decoding words."""
    read, number, store = fixture.read, fixture.number, fixture.store

    def copy_words(dst, src, count):
        for offset in range(0, 4 * count, 4):
            store(dst + offset, read(src + offset, 4))

    wrapper = fixture.case.entry == HOLDER
    if wrapper:
        fixture.enter(HOLDER, H, RETURN)
    fixture.enter(TIMED, H, 0x2B7044 if wrapper else RETURN)
    if not number(H + 0x8A, 1):
        fixture.enter(PREPARE, H, 0x2B721C)
        body = number(H + 0x0C)
        if body:
            copy_words(H + 0x50, body + 0x40, 6)
            fixture.call(number(number(body + 0x1AC) + 0x28), 0x2B7308, body, None)
        copy_words(H + 0x20, number(H + 0x10), 12)
        store(H + 0x88, b"\0")
        rollover = read(H + 0x78, 8)
        store(H + 0x70, b"\0" * 4)
        store(H + 0x80, rollover)
        store(H + 0x78, b"\0" * 8)

    body = number(H + 0x0C)
    if body:
        fixture.call(number(number(body + 0x1AC) + 0x20), 0x2B723C, body, fixture.dt)
    store(H + 0x8A, b"\0")

    if wrapper:
        fixture.enter(PUBLISH, H, 0x2B704C)
        body, pose = number(H + 0x0C), number(H + 0x10)
        if body and pose != body + 0x60:
            copy_words(pose, body + 0x60, 12)
            shape = number(H + 8)
            if shape and number(shape + 7, 1):
                values = unpack("<12f", read(pose, 48))
                local = unpack("<3f", read(shape + 0x2C, 12))
                for axis in range(3):
                    delta = sum(a * b for a, b in zip(values[axis:9:3], local))
                    store(pose + 36 + 4 * axis, pack("<f", values[9 + axis] - delta))
    return fixture.result()


CASES = (
    Case("unready null body", body=0),
    Case("ready null body with null pose", ready=0x80, body=0, pose=0),
    Case("unready body with external pose"),
    Case("ready body with external pose and disabled shape", ready=0x80, shape=SHAPE + 0x100),
    Case("ready body with enabled shape", ready=1, shape=SHAPE),
    Case("ready aliased body pose bypasses copy and shape", ready=0xFF,
         pose=BODY + 0x60, shape=SHAPE),
    Case("unready aliased body pose still prepares", pose=BODY + 0x60, shape=SHAPE),
    Case("alternate body slots", body=OTHER),
    Case("prepare mutates pose, ready and body table before timed call",
         prepare_writes=((H + 0x10, pack("<I", OTHER_POSE)), (H + 0x8A, b"\xB1"),
                         (BODY + 0x1AC, pack("<I", ALT_TABLE)), (BODY + 0x40, b"\0" * 24))),
    Case("prepare swaps body after velocity snapshot",
         prepare_writes=((H + 0x0C, pack("<I", OTHER)),)),
    Case("prepare removes body but still completes local preparation",
         prepare_writes=((H + 0x0C, pack("<I", 0)),)),
    Case("timed callback changes the pose data and enables shape adjustment",
         ready=1, timed_writes=((BODY + 0x60, POSE_STEP), (H + 8, pack("<I", SHAPE)),
                                (H + 0x8A, b"\xFF"))),
    Case("timed callback redirects body and pose before publication",
         timed_writes=((H + 0x0C, pack("<I", OTHER)), (H + 0x10, pack("<I", OTHER_POSE)))),
    Case("timed callback makes pose alias the replacement body", ready=1, shape=SHAPE,
         timed_writes=((H + 0x0C, pack("<I", OTHER)), (H + 0x10, pack("<I", OTHER + 0x60)))),
    Case("timed callback drops body and invalidates unused pose", ready=1,
         timed_writes=((H + 0x0C, pack("<II", 0, 0)), (H + 0x8A, b"\xC7"))),
    Case("direct timed entry prepares and clears without publishing", entry=TIMED,
         timed_writes=((BODY + 0x60, POSE_STEP),)),
    Case("direct ready timed entry clears without reading pose", entry=TIMED, ready=1, pose=0),
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage2", nargs="?", type=Path, default=ROOT / "analysis" / "stage2.bin")
    try:
        words, dt, body_slots = load_image(parser.parse_args().stage2)
        for case in CASES:
            try:
                actual, memory = execute(words, Fixture(case, dt, body_slots))
                expected, expected_memory = reference(Fixture(case, dt, body_slots))
            except ValueError as exc:
                raise ValueError(f"{case.name}: {exc}") from exc
            for index, (got, want) in enumerate(zip_longest(actual, expected)):
                if got != want:
                    raise ValueError(f"{case.name}, event {index}:\n  actual: {got}\n  expected: {want}")
            if memory != expected_memory:
                address = next(i for i, (got, want) in enumerate(zip(memory, expected_memory)) if got != want)
                raise ValueError(f"{case.name}: final fixture memory differs at {address:08X}")
    except (OSError, ValueError) as exc:
        raise SystemExit(f"FAIL: {exc}") from exc
    print(f"PASS: {len(CASES)} holder cases against {len(words)} local stage2.bin words")
    print(f"  002B7298 preparation; body +28/+20 calls stubbed (+20 f12 = {int.from_bytes(dt, 'little'):08X});")
    print("  ready-byte clear before conditional 002B7060 publication; outer caller unknown")


if __name__ == "__main__":
    main()
