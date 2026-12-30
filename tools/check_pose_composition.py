"""Bounded composition and pre-state checks for EE helper 00144850.

Runs only the helper's raw local stage2.bin words through a small COP2 macro
subset. Compares exact small integer cases with packed affine arithmetic;
does not establish caller conventions or general floating-point parity.
"""
from pathlib import Path
from random import Random
from struct import pack, unpack
import sys

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from ee_ref_14d6e0 import EE, RET, mac, frombits, bits  # noqa: E402

BASE = 0x100000
ENTRY = 0x144850
OWNER = 0x20000
INVERSE = 0x21000
OUT = 0x22000
FUNCTION_WORDS = (
    0xD8C40000, 0xD8C60010, 0xD8C70020, 0xD8AA0010, 0xD8AB0020, 0xD8A80000,
    0x4BE6333D, 0x4BE73B3D, 0x4BE6333D, 0x4BE5333D, 0x4B040143, 0x4B080243,
    0x4A470183, 0x4BC821BC, 0x4BC828BD, 0x4BC8330A, 0x4BC821BF, 0x4BCA28BC,
    0x4BCA3349, 0x4BCA21BE, 0x4BCA28BF, 0x4BCB3388, 0x4BCB21BD, 0x4BCB28BE,
    0x4BCB30BF, 0x4BC03BCB, 0x4A2D0318, 0x4BED6B3D, 0x4A4E0340, 0x4A2E0359,
    0x4BEF7B3D, 0x4A4E03E8, 0x4BEF7B3D, 0x4BEE7B3D, 0xF88C0000, 0xF88D0010,
    0x03E00008, 0xF88E0020,
)


def local_words():
    image = (ROOT / "analysis" / "stage2.bin").read_bytes()
    words = {BASE + i: int.from_bytes(image[i:i + 4], "little")
             for i in range(ENTRY-BASE, ENTRY-BASE+4*len(FUNCTION_WORDS), 4)}
    return words


class PoseEE(EE):
    def execute(self, pc):
        w = self.words[pc]
        op = w >> 26
        rs, rt = (w >> 21) & 31, (w >> 16) & 31
        simm = (w & 0xffff) - (0x10000 if w & 0x8000 else 0)
        if op in (0x36, 0x3e):  # LQC2 / SQC2
            address = (self.gpr[rs] + simm) & 0xffffffff
            if op == 0x36:
                self.vf[rt] = [frombits(self.rd(address + 4 * i, 4)) for i in range(4)]
            else:
                for i, lane in enumerate(self.vf[rt]):
                    self.wr(address + 4 * i, 4, bits(lane))
            return None
        return super().execute(pc)

    def cop2(self, w):
        rs, rt, rd, sa, fn = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63
        mask = (w >> 21) & 15
        lanes = [i for i in range(4) if mask & (8 >> i)]
        fd, fs, ft = sa, rd, rt
        vf, acc = self.vf, self.acc
        if not 0x10 <= rs <= 0x1f:
            raise NotImplementedError(f"COP2 transfer {w:08x}")
        if fn >= 0x3c:
            index = (sa << 2) | (w & 3)
            if index == 49:  # VMR32: sa encodes the opcode; Ft is the destination.
                src = vf[fs][:]  # Fs and Ft can alias.
                for i in lanes:
                    vf[ft][i] = src[(i + 1) % 4]
                return
            if 24 <= index <= 27:  # VMULA.{x,y,z,w}
                bc = index - 24
                for i in lanes:
                    acc[i] = mac(vf[fs][i] * vf[ft][bc])
                return
            if 8 <= index <= 11:  # VMADDA.{x,y,z,w}
                bc = index - 8
                for i in lanes:
                    acc[i] = mac(acc[i] + mac(vf[fs][i] * vf[ft][bc]))
                return
            raise NotImplementedError(f"COP2 special2 {index} at {self.pc:08x}")
        if fn in (0, 1, 2, 3):  # VADD.{x,y,z,w}
            bc = fn
            for i in lanes:
                vf[fd][i] = mac(vf[fs][i] + vf[ft][bc])
            return
        if fn in (8, 9, 10, 11):  # VMADD.{x,y,z,w}
            bc = fn - 8
            for i in lanes:
                vf[fd][i] = mac(acc[i] + mac(vf[fs][i] * vf[ft][bc]))
            return
        if fn in (24, 25, 26, 27):  # VMUL.{x,y,z,w}
            bc = fn - 24
            for i in lanes:
                vf[fd][i] = mac(vf[fs][i] * vf[ft][bc])
            return
        if fn == 40:  # VADD (component-wise)
            for i in lanes:
                vf[fd][i] = mac(vf[fs][i] + vf[ft][i])
            return
        raise NotImplementedError(f"COP2 special1 {fn} at {self.pc:08x}")


def run(owner, inverse, words, vf5_yz=(0.0, 0.0), vf9_yz=(0.0, 0.0), dest=OUT):
    ee = PoseEE(words)
    # 00144874 replaces all of VF5 before 00144878 patches its x lane.
    ee.vf[5][1:3] = vf5_yz
    ee.vf[9][1:3] = vf9_yz
    for base, values in ((OWNER, owner), (INVERSE, inverse)):
        if len(values) != 12:
            raise ValueError("pose inputs must each contain 12 float words")
        for index, value in enumerate(values):
            ee.putf(base + 4 * index, value)
    ee.gpr[4], ee.gpr[5], ee.gpr[6], ee.gpr[31] = dest, OWNER, INVERSE, RET
    if not ee.run(ENTRY, limit=64):
        raise AssertionError("helper did not return")
    return tuple(ee.getf(dest + 4 * i) for i in range(12))


def main(invoke=None):
    words = local_words()
    actual = tuple(words[ENTRY + 4 * i] for i in range(len(FUNCTION_WORDS)))
    if actual != FUNCTION_WORDS:
        raise SystemExit("00144850 words differ from the checked local sequence")

    # Four packed triples: three basis rows and a translation row.
    owner = tuple(float(i + 1) for i in range(12))
    inverse = tuple(float(21 + i) for i in range(12))
    zero_state = run(owner, inverse, words)
    vf5_seeded = run(owner, inverse, words, vf5_yz=(7.0, -3.0))
    vf9_seeded = run(owner, inverse, words, vf9_yz=(5.0, 11.0))
    expected = tuple(
        sum(owner[3*r + k] * inverse[3*k + c] for k in range(3))
        + (inverse[9 + c] if r == 3 else 0)
        for r in range(4) for c in range(3)
    )
    if zero_state != expected:
        raise SystemExit(f"packed affine mismatch: {zero_state} != {expected}")
    if vf5_seeded != zero_state:
        raise SystemExit("unexpected output dependency on VF5 y/z")
    if vf9_seeded != zero_state:
        raise SystemExit("unexpected output dependency on VF9 y/z")
    rng=Random(0x144850)
    for case in range(1000):
        a,b=([rng.randint(-32,32) for _ in range(12)] for _ in range(2))
        rows=[a[i:i+3]+[int(i==9)] for i in range(0,12,3)]
        expected=tuple(sum(x*y for x,y in zip(row,b[c::3]))
                       for row in rows for c in range(3))
        if run(a,b,words,dest=OWNER)!=expected:
            raise AssertionError(f"EE alias product {case}")
        if invoke:
            right=pack("<12f",*b)
            ok,data=invoke("probe_pose_product",pack("<12f",*a),right)
            if ok!=1 or unpack("<12f",data[0].raw)!=expected or data[1].raw!=right:
                raise AssertionError(f"native alias product {case}")
    if invoke:
        for value in (float("nan"),float("inf"),3e38):
            args=[pack("<12f",*([value]*12)),pack("<12f",*([2]*12))]
            ok,data=invoke("probe_pose_product",*args)
            if ok or [buf.raw for buf in data]!=args:
                raise AssertionError("pose rejection modified inputs")
        print("PASS 1000 EE/Windows/ARM64 in-place pose products and 3 atomic rejections")
    print(f"PASS 00144850: {len(FUNCTION_WORDS)} exact local words, 12 packed affine outputs match")
    print(f"  output: {zero_state}")
    print("  independently seeding VF5 or VF9 y/z leaves this result unchanged")


if __name__ == "__main__":
    main()
