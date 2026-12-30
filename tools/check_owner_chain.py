"""0046D7B8 pose slice only: no allocation, publication or lifecycle calls.

Run with a private host probe DLL path, or call main(invoke) from the geometry
bridge with owner_chain_test.c linked and probe_owner_chain exported.
"""
import ctypes
from hashlib import sha256
from pathlib import Path
from random import Random
from struct import Struct, iter_unpack
import sys

import check_pose_composition as pose

POSE = Struct("<12f")
SP = 0x30000
ENTRY_POSE = 0x40000
SCRATCH = SP + 0x20
STOP = 0x46D884


def local_words():
    image = (pose.ROOT / "analysis/stage2.bin").read_bytes()
    words = {}
    for start, end, digest in (
        (0x46D7B8, STOP, "3d734895519be60c4ae20905f4d155ea2e74891e73404886f64fe72082055cc3"),
        (0x147730, 0x147874, "0136d3b234e217ffa547380e4ead5d3d36ee8ed6b4b12b17ff420fde78f4a653"),
    ):
        data = image[start-pose.BASE:end-pose.BASE]
        if sha256(data).hexdigest() != digest:
            raise ValueError(f"{start:08X}: unexpected local instructions")
        words.update((start + 4*i, w) for i, (w,) in enumerate(iter_unpack("<I", data)))
    product = pose.local_words()
    if tuple(product.values()) != pose.FUNCTION_WORDS:
        raise ValueError("00144850: unexpected local instructions")
    words.update(product)
    return words


class Chain(pose.PoseEE):
    def execute(self, pc):
        w = self.words[pc]
        if w >> 26 == 3:  # JAL: parent handles branch and delay slot
            self.gpr[31] = pc + 8
        elif w == 0xFFBF0030:  # SD/LD ra in 00147730
            self.wr(self.gpr[29] + 48, 8, self.gpr[31])
            return
        elif w == 0xDFBF0030:
            self.gpr[31] = self.rd(self.gpr[29] + 48, 8)
            return
        elif w in (0x46000847, 0x46000807):  # NEG.S f1/f0,f1
            self.fpr[(w >> 6) & 31] = self.fpr[1] ^ 0x80000000
            return
        return super().execute(pc)

    def values(self, address):
        return tuple(self.getf(address + 4*i) for i in range(12))

    def check_slice(self, owner, entry):
        # Saved s0 and s3 after construction, with the caller frame allocated.
        self.gpr[16], self.gpr[19], self.gpr[29] = ENTRY_POSE, pose.OWNER, SP
        for base, values in ((ENTRY_POSE, entry), (pose.OWNER, owner)):
            for i, value in enumerate(values):
                self.putf(base + 4*i, value)
        # Fixed straight-line blocks including the delay slot of every JAL/JR.
        for start, end, target in (
            (0x46D7F0, 0x46D874, 0x147730),
            (0x147730, 0x1477BC, 0x1477C8),
            (0x1477C8, 0x147874, 0x1477BC),
            (0x1477BC, 0x1477C8, 0x46D874),
            (0x46D874, STOP, pose.ENTRY),
            (pose.ENTRY, pose.ENTRY + 4*len(pose.FUNCTION_WORDS), STOP),
        ):
            for pc in range(start, end, 4):
                expected = (True, target) if pc == end-8 else None
                if self.execute(pc) != expected:
                    raise AssertionError(f"unexpected control flow at {pc:08X}")
            if target == 0x147730:
                if self.gpr[4] != SCRATCH or self.values(SCRATCH) != entry:
                    raise AssertionError("incorrect caller copy")
            elif target == 0x1477C8:
                if self.gpr[4:6] != [SCRATCH, SP-64] or self.values(SP-64) != entry:
                    raise AssertionError("incorrect wrapper copy")
            elif target == pose.ENTRY:
                if self.gpr[4:7] != [pose.OWNER, pose.OWNER, SCRATCH] or self.gpr[29] != SP:
                    raise AssertionError("incorrect composition arguments or frame")
                inverse = self.values(SCRATCH)
        if self.values(ENTRY_POSE) != entry or self.values(SCRATCH) != inverse:
            raise AssertionError("entry or inverse clobbered")
        return self.values(pose.OWNER), inverse


def main(invoke):
    words = local_words()
    rng = Random(0x46D7B8)
    for case in range(1000):
        # All products and partial sums fit exactly in binary32. Compare
        # numerically so the sign of a zero is outside the claim.
        owner, entry = (tuple(rng.randint(-32, 32) for _ in range(12)) for _ in range(2))
        result, inverse = Chain(words).check_slice(owner, entry)
        source = POSE.pack(*entry)
        ok, data = invoke("probe_owner_chain", POSE.pack(*owner), source, b"\xA5"*48)
        if ok != 1 or data[1].raw != source or POSE.unpack(data[2].raw) != inverse:
            raise AssertionError(f"entry/inverse mismatch: case {case}")
        if POSE.unpack(data[0].raw) != result:
            raise AssertionError(f"owner mismatch: case {case}")

    # Native safety contract only: a failed stage must leave the owner intact.
    for left, right in ((1, float("nan")), (1, 3e38), (float("inf"), 1), (3e38, 2)):
        args = (POSE.pack(*([left]*12)), POSE.pack(*([right]*12)))
        ok, data = invoke("probe_owner_chain", *args, bytes(48))
        if ok != 0 or (data[0].raw, data[1].raw) != args:
            raise AssertionError(f"unsafe rejection: {left}, {right}")
    print("PASS 0046D7B8: 1000 exact integer copies, inverses and in-place products; 4 native rejections")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: check_owner_chain.py PATH_TO_PROBE_DLL")
    dll = ctypes.CDLL(str(Path(sys.argv[1]).resolve()))

    def host(name, *args):
        buffers = [ctypes.create_string_buffer(blob, len(blob)) for blob in args]
        return getattr(dll, name)(*buffers), buffers

    main(host)
