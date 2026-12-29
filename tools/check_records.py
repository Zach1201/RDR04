"""Compare record recycling and holder replacement to local EE snapshots."""
import ctypes
import hashlib
import struct

from check_assets_arm import (DATA, RETURN, ROOT, STACK, UC_ARCH_ARM64, UC_MODE_ARM,
                              UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                              UC_ARM64_REG_X0, Uc, check, load)

OUT = ROOT / "analysis"
SIZE = 65536


def run():
    image = (OUT / "stage2.bin").read_bytes()
    check(hashlib.sha256(image).hexdigest() ==
          "d1756feca6c1c4574afc28b40a718ef68963c40a8b2ad019e880bc8f4abcfc91", "image mismatch")
    initial = (OUT / "release-input.bin").read_bytes()
    expected = (OUT / "release-reference.bin").read_bytes()
    check(len(initial) == len(expected) == 14*SIZE, "record fixture size")
    dll = ctypes.CDLL(str(OUT / "record-test.dll"))
    dll.probe_record.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    symbols = load(cpu, "librecord-check.so")
    cpu.mem_map(STACK, SIZE, 3)
    cpu.mem_map(DATA, SIZE, 3)
    cpu.mem_map(DATA+SIZE, (len(image)+4095) & ~4095, 1)
    cpu.mem_write(DATA+SIZE, image)
    cpu.mem_map(RETURN, 4096, 5)

    def compare(name, before, after, status):
        memory = ctypes.create_string_buffer(before, SIZE)
        check(dll.probe_record(memory, image) == status, name+" host status")
        cpu.mem_write(DATA, before)
        cpu.reg_write(UC_ARM64_REG_X0, DATA)
        cpu.reg_write(UC_ARM64_REG_X0+1, DATA+SIZE)
        cpu.reg_write(UC_ARM64_REG_LR, RETURN)
        cpu.reg_write(UC_ARM64_REG_SP, STACK+SIZE)
        cpu.emu_start(symbols["probe_record"], RETURN, count=200000)
        check(cpu.reg_read(UC_ARM64_REG_PC) == RETURN, name+" instruction budget")
        check(cpu.reg_read(UC_ARM64_REG_X0) == status, name+" ARM status")
        for arch, data in (("Windows", memory.raw), ("ARM", cpu.mem_read(DATA, SIZE))):
            if data != after:
                i = next(i for i in range(SIZE) if data[i] != after[i])
                raise ValueError(f"{name} {arch} at {i:04X}: got {data[i]:02X}, expected {after[i]:02X}")

    for i in range(14):
        region = slice(i*SIZE, (i+1)*SIZE)
        compare(f"release {i}", initial[region], expected[region], 1)
    for data, group, holder, body in ((initial, 33, 0xa2e0, 0xa380), (expected, 43, 0x8600, 0)):
        state = data[-SIZE:]
        check(struct.unpack_from("<H", state, 0xa2d0)[0] == group and
              struct.unpack_from("<I", state, 0xa2d4)[0] == holder and
              struct.unpack_from("<I", state, holder)[0] == 0x8400 and
              struct.unpack_from("<I", state, holder+12)[0] == body, "holder transition")
    # Mutate the external-holder fixture with both free lists populated.
    cases = [
        ("unsupported tag", 0x9007, "B", 2), ("released key", 0x9007, "B", 6),
        ("empty key count", 0x8002, "H", 0), ("key capacity", 0x8004, "H", 11),
        ("record capacity", 0x8024, "H", 7), ("link capacity", 0x8038, "H", 5),
        ("group capacity", 0x80dc, "H", 9), ("bad manager", 0x8084, "I", 0),
        ("wrapping pool", 0x8034, "I", 0xfffffffc), ("bad index", 0x910e, "H", 6),
        ("bad holder", 0xa2d4, "I", 0), ("wrong holder key", 0x8504, "H", 6),
        ("wrong object key", 0x8408, "H", 1), ("unknown object", 0x8400, "I", 0x507198),
        ("occupied key slot", 0x920c, "H", 0), ("duplicate key", 0x9202, "H", 7),
        ("bad link stride", 0xa370, "I", 0xc004), ("wrong link owner", 0xc014, "I", 0),
        ("cyclic link pool", 0xc018, "H", 2), ("invalid free record", 0x9300, "H", 6),
        ("duplicate free record", 0x9300, "H", 1), ("bad backlink", 0xa582, "H", 0),
        ("unreachable record", 0x931e, "H", 65535), ("empty counter", 0x8026, "H", 0),
    ]
    for name, address, fmt, value in cases:
        damaged = bytearray(initial[SIZE:2*SIZE])
        struct.pack_into("<"+fmt, damaged, address, value)
        compare(name, bytes(damaged), damaged, 0)
    compare("second release", expected[:SIZE], expected[:SIZE], 0)
    ready = bytearray((OUT / "register-input.bin").read_bytes())
    check(len(ready) == SIZE, "registration fixture size")
    ready[0x101] = 1
    registration = [
        ("bad holder table", 0x868c, "I", 0), ("bound holder", 0x8604, "H", 1),
        ("bound object", 0x8408, "H", 3), ("bad free key", 0x920c, "H", 10),
        ("no keys", 0x8002, "H", 10), ("no links", 0x9302, "H", 65535),
        ("missing shape", 0x870c, "I", 0), ("bad radius", 0x8838, "I", 0x7fc00000),
        ("bad grid head", 0x9332, "H", 9), ("full changed list", 0x808e, "H", 6),
        ("null flags", 0x8094, "I", 0), ("busy link", 0xc014, "I", 0x8400),
        ("duplicate free key", 0x9204, "H", 7), ("bad stack member", 0x9206, "H", 10),
    ]
    for name, address, fmt, value in registration:
        damaged = ready.copy()
        struct.pack_into("<"+fmt, damaged, address, value)
        compare(name, bytes(damaged), damaged, 0)
    struct.pack_into("<H", ready, 0x9300, 65535)
    struct.pack_into("<H", ready, 0x8604, 9)
    empty = ready.copy()
    struct.pack_into("<H", empty, 0x8604, 65535)
    compare("empty record pool", bytes(ready), empty, 2)
    print(f"PASS Windows and emulated ARM64: 14 MIPS release cases including 2 immediate takes "
          f"and 5 re-registrations; empty pool; {len(cases)+len(registration)+1} rejections without writes")

    entries = (OUT / "entry-input.bin").read_bytes()
    results = (OUT / "entry-reference.bin").read_bytes()
    modes = ("replace", "wrap", "outside", "secondary", "pose", "missing", "sentinel",
             "node", "node-alt", "fallback")
    check(len(entries) == len(results) == len(modes)*SIZE, "entry fixture size")
    for i, mode in enumerate(modes):
        region = slice(i*SIZE, (i+1)*SIZE)
        before, after = entries[region], results[region]
        if mode in ("missing", "sentinel"):
            check(after[0x6150:0x6154] == b"\xff\xff\0\0", "EE sentinel delay slot")
            compare(mode, before, before, 0)
            continue
        node = mode in ("node", "node-alt")
        matrix = 0x6d30 if node else 0x6060
        pose = before[matrix:matrix+48]
        check(struct.unpack_from("<I", after, 0x615c)[0] == (0x6bb0 if node else 0), "pose node")
        check(after[0x8410:0x8440] == pose != before[0x8410:0x8440], "pose copy")
        if mode == "pose":
            check(after[0x8000:] == before[0x8000:0x8410]+pose+before[0x8440:], "gate skip")
            compare(mode, before, after, 1)
            continue
        check(struct.unpack_from("<III", after, 0x6150) == (7, 0x8400, 0x8600), "entry result")
        check(struct.unpack_from("<I", after, 0xa2d4)[0] == 0x8600 and
              struct.unpack_from("<H", after, 0xa2d0)[0] == (1 if mode == "outside" else 43)
              and after[0x9007] == (5 if mode == "secondary" else 1), "replacement membership")
        check(struct.unpack_from("<IH2xIII", after, 0x8600) == (0x8400, 7, 0x8800, 0, matrix)
              and after[0x8620:0x8650] == pose and after[0x8650:0x8668] == bytes(24)
              and struct.unpack_from("<I", after, 0x868c)[0] == 0x507508, "bodyless binding")
        check(struct.unpack_from("<IBxB", after, 0x8444) == (0 if mode == "wrap" else 15071, 1, 0),
              "object state after release wrapper")
        compare(mode, before, after, 2)

    rejected = [
        ("entry count", 0x60c4, "H", 3), ("entry index", 0x60c4, "H", 1),
        ("definitions", 0x6238, "H", 4), ("definition address", 0x6304, "I", 0xfffffffc),
        ("bad name", 0x6504, "I", 0xfffffff0), ("key range", 0x65c4, "I", 10),
        ("bad pose parent", 0x60b0, "I", 0x6400), ("stale pose", 0x615c, "I", 0x6400),
        ("wrong manager", 0x118, "I", 0), ("stale key", 0x8408, "H", 1),
        ("invalid tag", 0x9007, "B", 3), ("wrong record", 0x910e, "H", 6),
        ("null allocation", 0x11c, "I", 0), ("unaligned allocation", 0x11c, "I", 0x8604),
        ("embedded allocation", 0x11c, "I", 0xa2e0), ("object alias", 0x11c, "I", 0x8400),
        ("manager alias", 0x11c, "I", 0x8000), ("link pool alias", 0x11c, "I", 0xc000),
        ("invalid pose", 0x6084, "I", 0x7fc00000),
        ("unmapped allocation", 0x11c, "I", 0xfff0), ("bad new grid", 0x94ae, "H", 6),
        ("late missing shape", 0x870c, "I", 0), ("late full list", 0x808e, "H", 6),
        ("late bad radius", 0x8838, "I", 0x7f800000),
    ]
    for name, address, fmt, value in rejected:
        damaged = bytearray(entries[:SIZE])
        struct.pack_into("<"+fmt, damaged, address, value)
        compare(name, bytes(damaged), damaged, 0)
    pose_rejected = [
        ("node count", 0x6900, "B", 3), ("pose index", 0x6c1c, "H", 2),
        ("wrapping poses", 0x6a08, "I", 0xfffffff0), ("null nodes", 0x6908, "I", 0),
        ("pose alias", 0x11c, "I", 0x6d30), ("unterminated name", 0x6160, "32s", b"x"*32),
    ]
    for name, address, fmt, value in pose_rejected:
        start = modes.index("node")*SIZE
        damaged = bytearray(entries[start:start+SIZE])
        struct.pack_into("<"+fmt, damaged, address, value)
        compare(name, bytes(damaged), damaged, 0)
    print(f"PASS Windows and emulated ARM64: 7 MIPS holder replacements, pose-only branch, "
          f"2 EE loop guards and {len(rejected)+len(pose_rejected)} malformed entries rejected without writes")
    check_placement(compare)


def check_placement(compare):
    modes = ("park-middle", "park-again", "grid-same", "grid-other", "secondary-grid",
             "outside", "outside-again", "setup", "setup-external", "setup-off",
             "setup-miss", "restore", "restore-alt", "sentinel", "activate",
             "activate-null", "setup-activate", "wrap", "restore-double", "secondary-park",
             "park-wrap", "activate-bound", "entry-owner", "entry-middle", "entry-alt",
             "entry-outside", "tick", "tick-motion", "tick-empty", "tick-disabled", "tick-full",
             "link", "link-activate-tick", "motion-pose", "motion-delta")
    initial = (OUT / "placement-input.bin").read_bytes()
    expected = (OUT / "placement-reference.bin").read_bytes()
    check(len(initial) == len(expected) == len(modes)*SIZE, "placement fixture size")
    inputs = {}
    for i, mode in enumerate(modes):
        region = slice(i*SIZE, (i+1)*SIZE)
        before, after = initial[region], expected[region]
        inputs[mode] = before
        if mode == "secondary-park":
            check(after[0x9007] == 5 and after[0x930a:0x930c] == b"\1\0", "secondary park risk")
            compare(mode, before, before, 0)
            continue
        compare(mode, before, after, 1)
        for start, n in ((0x8002, 4), (0x8070, 8), (0x9100, 20), (0x9200, 20),
                         (0x9300, 10), (0xa2d4, 4), (0xa370, 4), (0xc000, 48)):
            check(after[start:start+n] == before[start:start+n], f"{mode}: pool or cursor changed")
        h, = struct.unpack_from("<I", after, 0xa2d4)
        check(struct.unpack_from("<IH", after, h) == (0x8400, 7) and
              before[h+140:h+144] == after[h+140:h+144], mode+" holder identity")
        if mode in ("setup", "setup-external", "setup-activate", "wrap"):
            check(struct.unpack_from("<II", after, h+12) == (0, 0x6060)
                  and after[0x8480:0x8484] == after[0x6160:0x6164], mode+" in-place binding")
        if mode == "setup-off":
            check(before[h:h+0x90] == after[h:h+0x90], "disabled binding changed holder")
        if mode in ("park-middle", "park-again", "setup", "setup-external", "setup-off"):
            check(struct.unpack_from("<H", after, 0x930a)[0] == 1 and
                  struct.unpack_from("<IBxB", after, 0x8444) == (15071, 1, 0), mode+" mark")
        if mode in ("grid-same", "restore-double"):
            check(struct.unpack_from("<H", after, 0x944a)[0] == 1 and
                  struct.unpack_from("<H", after, 0x808e)[0] == 1, mode+" same-group reinsertion")
        if mode in ("setup-activate", "wrap", "activate", "activate-null", "restore-double",
                    "activate-bound") or mode.startswith("entry-"):
            check(after[0x60cc] == 1 and after[0x6168] == 0 and
                  after[0x617c:0x6180] == after[0x6178:0x617c], mode+" owner flags")
        if mode == "park-wrap":
            check(struct.unpack_from("<IB", after, 0x8444) == (0, 1), "wrapped marker")
        if mode == "activate-bound" or mode.startswith("entry-"):
            check(after[0x6060:0x6090] == after[0x7210:0x7240] == before[0x5200:0x5230]
                  and after[0x7240:0x7259] == bytes(25) and after[0x726c:0x7270] == bytes(4)
                  and after[0x7259:0x725c] == b"ZZZ", mode+" pose reset")
            check(after[0x8410:0x8440] == before[0x8410:0x8440], mode+" premature object update")
        if mode.startswith("entry-"):
            group = {"entry-middle": 43, "entry-outside": 1}.get(mode, 33)
            check(after[0x600c] == 1 and struct.unpack_from("<I", after, 0x60c0)[0] == 0x7200
                  and struct.unpack_from("<H", after, 0xa2d0)[0] == group
                  and after[0x9007] == (5 if mode == "entry-alt" else 1)
                  and struct.unpack_from("<H", after, 0x808e)[0] == int(group != 1), mode+" activation")
            check(struct.unpack_from("<Ifff", after, 0x725c) == (0x8400, 0.75, 0.25, 2.0)
                  and after[0x7270] == 1 and struct.unpack_from("<I", after, 0x60e8)[0] == 0x7240,
                  mode+" owner links")
        if mode.startswith("tick"):
            pose = before[0x8410:0x8440] if mode == "tick-empty" else before[0x6060:0x6090]
            check(after[0x8410:0x8440] == pose, mode+" pose publication")
            if mode in ("tick-motion", "tick-disabled"):
                check(struct.unpack_from("<ff", after, 0x7308) == (10.25, 2.5), mode+" delta")
            if mode in ("tick-disabled", "tick-full"):
                check(after[0xd654:0xdca8] == before[0xd654:0xdca8], mode+" queue untouched")
            else:
                count = 200 if mode == "tick-motion" else 1
                check(struct.unpack_from("<I", after, 0xd658)[0] == count and
                      struct.unpack_from("<fI", after, 0xd654+8*count) == (0.375, 0x6000), mode+" queue")
        if mode.startswith("link"):
            check(struct.unpack_from("<I", after, 0x5004)[0] == 0x6000 and
                  struct.unpack_from("<II", after, 0x6160) == (0x7400, 0x4380) and
                  struct.unpack_from("<5I", after, 0x7400) == (0, 0x46da00, 0x5a5a5a5a, 0x6000, 3),
                  mode+" callback binding")
            if mode == "link-activate-tick":
                check(struct.unpack_from("<I", after, 0x8480)[0] == 0x7400 and
                      after[0x8410:0x8440] == before[0x5200:0x5230] and
                      struct.unpack_from("<H", after, 0xa2d0)[0] == 33 and
                      struct.unpack_from("<IfI", after, 0xd658) == (1, 0.375, 0x6000),
                      mode+" callback publication, queue and unchanged grid")
        if mode.startswith("motion-"):
            expected_call = ((0x191008, 0x7200, 0x5100) if mode == "motion-pose" else
                             (0x190a28, 0x7200, 0x3e000000))
            check(struct.unpack_from("<III", after, 0x130) == expected_call and
                  after[:0x130]+after[0x13c:] == before[:0x130]+before[0x13c:], mode+" boundary")
        check(after[0x104] == int(mode not in ("wrap", "grid-other")), mode+" object predicate")

    rejected = [
        ("park-middle", "freed key", 0x9007, "B", 6),
        ("park-middle", "cycle", 0xa580, "H", 0),
        ("park-middle", "not reachable", 0x944a, "H", 65535),
        ("park-middle", "bad backlink", 0xa2c2, "H", 2),
        ("park-middle", "bad group one", 0x930a, "H", 6),
        ("park-middle", "full group one", 0x8098, "H", 6),
        ("park-middle", "missing counter", 0x8026, "H", 0),
        ("grid-same", "full changed list", 0x808e, "H", 6),
        ("grid-same", "unmapped flags", 0x8094, "I", 0),
        ("grid-other", "invalid destination", 0x94ae, "H", 7),
        ("restore", "secondary group one", 0x9007, "B", 5),
        ("restore", "unknown manager", 0x8084, "I", 0),
        ("restore", "bad key", 0x60c4, "I", 10),
        ("restore", "nan pose", 0x8434, "I", 0x7fc00000),
        ("restore-alt", "bad secondary head", 0x94b4, "H", 6),
        ("setup", "unknown holder", 0xa36c, "I", 0),
        ("setup", "holder key mismatch", 0xa2e4, "H", 4),
        ("setup", "unknown object", 0x8400, "I", 0),
        ("setup", "holder alias", 0xa2d4, "I", 0xa020),
        ("setup", "invalid registry count", 0x6238, "H", 4),
        ("setup", "late group corruption", 0x930a, "H", 1),
        ("activate", "unbound block", 0x60c0, "I", 0x7200),
        ("activate", "wrong owner", 0x6000, "I", 0),
        ("activate", "bad object", 0x60c8, "I", 0xfffffffc),
        ("activate", "late bad key", 0x60c4, "I", 65536),
        ("activate-bound", "wrong pose destination", 0x7200, "I", 0x8410),
        ("activate-bound", "stale object", 0x725c, "I", 0),
        ("activate-bound", "late grid failure", 0x8094, "I", 0),
        ("entry-owner", "wrong gameplay table", 0x3000, "I", 0),
        ("entry-owner", "entry count", 0x3118, "I", 3),
        ("entry-owner", "entry index", 0x3118, "I", 1),
        ("entry-owner", "wrapping entry list", 0x30d4, "I", 0xffffff00),
        ("entry-owner", "owner count", 0x4410, "H", 3),
        ("entry-owner", "owner index", 0x4410, "H", 1),
        ("entry-owner", "owner pointer", 0x5004, "I", 0x6100),
        ("entry-owner", "stale pose", 0x4388, "I", 0x5110),
        ("entry-owner", "bad pose result", 0x522c, "I", 0x7f800000),
        ("entry-owner", "already bound", 0x60c0, "I", 0x7300),
        ("entry-owner", "shape absent", 0x870c, "I", 0),
        ("entry-owner", "record alias", 0x11c, "I", 0xa380),
        ("entry-owner", "owner alias", 0x11c, "I", 0x6080),
        ("entry-owner", "callback alias", 0x11c, "I", 0x7400),
        ("entry-owner", "stale entry pointer", 0x6164, "I", 0x4000),
        ("entry-owner", "unmapped allocation", 0x11c, "I", 0x11000),
        ("entry-middle", "late grid failure", 0x94ae, "H", 6),
        ("tick", "unsupported parent", 0x60b0, "I", 0x7300),
        ("tick", "wrong object table", 0x8400, "I", 0),
        ("tick-motion", "bad motion pointer", 0x60b8, "I", 0xfffffffc),
        ("tick-motion", "nonfinite delta", 0x120, "I", 0x7fc00000),
        ("tick-motion", "invalid queue group", 0x6014, "I", 2),
        ("tick-motion", "queue over capacity", 0xd658, "I", 201),
        ("link", "array needs growth", 0x4410, "H", 1),
        ("link", "slot occupied", 0x5004, "I", 0x6000),
        ("link", "unmapped names", 0x4404, "I", 0),
        ("link", "missing name", 0x5400, "I", 0x646362),
        ("link", "bad registry count", 0x6250, "H", 4),
        ("link", "wrong first match", 0x561c, "I", 0x636261),
        ("link", "callback occupied", 0x6160, "I", 0x7400),
        ("link", "different entry", 0x6164, "I", 0x4000),
        ("link", "destination overlaps owner", 0x440c, "I", 0x6060),
        ("link", "callback overlaps owner", 0x12c, "I", 0x6060),
        ("link", "callback overlaps destination", 0x12c, "I", 0x5000),
        ("link", "partial allocation", 0x12c, "I", 0xfff0),
        ("motion-pose", "null pose", 0x4388, "I", 0),
        ("motion-pose", "unbound owner", 0x6164, "I", 0),
        ("motion-pose", "bad pose destination", 0x7200, "I", 0x8410),
        ("motion-delta", "null block", 0x60c0, "I", 0),
        ("motion-delta", "nonfinite delta", 0x120, "I", 0x7f800000),
    ]
    for mode, name, addr, fmt, value in rejected:
        damaged = bytearray(inputs[mode])
        struct.pack_into("<"+fmt, damaged, addr, value)
        compare(mode+" "+name, bytes(damaged), damaged, 0)
    print(f"PASS Windows and emulated ARM64: {len(modes)-1} MIPS placement/owner cases, "
          f"secondary parking guard and {len(rejected)} invalid cases without writes")


if __name__ == "__main__":
    run()
