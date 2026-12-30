"""Offline check of the five accepted postfilter paths in query-enum.txt."""
from pathlib import Path
from struct import unpack_from


# s3 setup, jalr, head base load, expected field, record size, method
# The second 704-byte list inherits a0 from the first list's exit.
SITES = (
    (0x2BD630, 0x2BD690, 0x2BD5E4, 0x34, 704, 0xA8),
    (0x2BD6F4, 0x2BD750, 0x2BD6A4, 0x34, 704, 0xA8),
    (0x2BD7C0, 0x2BD81C, 0x2BD79C, 0x44, 12, 0xAC),
    (0x2BD88C, 0x2BD8E4, 0x2BD868, 0x54, 12, 0xB0),
    (0x2BD958, 0x2BD9B4, 0x2BD934, 0x20, 12, 0xB4),
)


def signed(x):
    return ((x + 0x80000000) & 0xFFFFFFFF) - 0x80000000


def run():
    image = (Path(__file__).resolve().parents[1] / "analysis/stage2.bin").read_bytes()

    def word(pc):
        return unpack_from("<I", image, pc - 0x100000)[0]

    owner, table, target = 0x1000, 0x2000, 0x3000
    bases = {owner + off: off << 20 for off in (0x34, 0x44, 0x54, 0x20)}
    for setup, call, head, field, stride, method in SITES:
        # Audit head, postfilter subtraction and next-link base loads.
        offsets = []
        for pc in (head, call - 28, call + 20):
            w = word(pc)
            if w >> 21 != 0x8E200000 >> 21 or w & 0xFFFF != field:
                raise AssertionError(f"{pc:08X}: expected lw from s1+{field:#x}, got {w:08X}")
            offsets.append(f"{w & 0xFFFF:#x}")

        mem = {**bases, owner + 0x84: table, table + method: target}
        # Skip the predicate call; enter its beq with v0=1 (accepted).
        # Include the branch delay slot and stop after the jalr delay slot.
        pcs = [setup, setup + 4]
        if call == 0x2BD9B4:
            pcs.append(setup + 8)
        pcs.extend(range(call - 36, call + 8, 4))
        code = []
        for pc in pcs:
            w = word(pc)
            code.append((w >> 26, w >> 21 & 31, w >> 16 & 31,
                         w >> 11 & 31, w >> 6 & 31, w & 63, w & 65535))
        if word(call - 36) != 0x1040000A or word(call) != 0x0040F809:
            raise AssertionError(f"{call:08X}: unexpected control flow")

        for index in range(65535):  # 0xffff terminates a list
            r = [0] * 32
            r[2], r[16], r[17], r[18] = 1, bases[owner + field] + stride * index, owner, 7
            dest = None
            for op, s, t, d, shift, fn, imm in code:
                if op == 15:
                    r[t] = signed(imm << 16)
                elif op == 13:
                    r[t] = r[s] | imm
                elif op == 9:
                    r[t] = signed(r[s] + (imm ^ 32768) - 32768)
                elif op == 4 and r[s] != r[t]:
                    continue
                elif op == 35:
                    r[t] = mem[r[s] + (imm ^ 32768) - 32768]
                elif op == 12:
                    r[t] = r[s] & imm
                elif op == 0 and fn == 45:
                    r[d] = r[s] + r[t]
                elif op == 0 and fn == 35:
                    r[d] = signed(r[s] - r[t])
                elif op == 0 and fn == 24:
                    # EE MULT writes low product directly to rd; no MFLO here.
                    r[d] = signed(r[s] * r[t])
                elif op == 0 and fn == 3:
                    r[d] = signed(r[t]) >> shift
                elif op == 0 and fn == 9:
                    dest, r[d] = r[s], call + 8
                else:
                    raise ValueError(f"{call:08X}: unexpected {op=} {fn=}")
            if (dest, r[4], r[5], r[6]) != (target, owner, index, 7):
                raise AssertionError(f"{call:08X}: expected index {index}, got {r[5]}, "
                                     f"{dest=}, args={r[4:7]}")
        print(f"PASS {call:08X} method +{method:#x}, head/post/link {'/'.join(offsets)}, "
              f"stride {stride}, a1=0..65534")


if __name__ == "__main__":
    run()
