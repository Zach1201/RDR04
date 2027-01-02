"""Compare checked geometry on Windows and emulated Android against EE fixtures."""
import ctypes
import json
from pathlib import Path
import struct
import sys
import check_leaf_gate
import check_frame_timing
import check_local_segment
import check_nested_receiver
import check_mesh_face
import check_mesh_walk
import check_mesh_publication
import check_pose_composition
import check_owner_chain
import check_impact_dispatch
import check_candidate
import check_broadphase_lists
import check_group_map
import check_segment_box
import check_traversal_helper
import check_traversal_pair
import check_traversal_exit
from traversal_rejections import run_rejections

from check_assets_arm import (DATA, RETURN, ROOT, STACK, UC_ARCH_ARM64, UC_MODE_ARM,
                              UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                              UC_ARM64_REG_X0, Uc, check, load)

OUT = ROOT / "analysis"
U32 = struct.Struct("<I")
SENTINEL = U32.pack(0xdeadbeef)


def run():
    dll = ctypes.CDLL(str(OUT/"geometry-test.dll"))
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    symbols = load(cpu, "libgeometry-check.so")
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(DATA, 0x10000, 3)
    cpu.mem_map(RETURN, 4096, 5)

    def invoke(name, *args):
        large = name in ("probe_joined","probe_bus_lists","probe_bus_scene","probe_mesh_face",
                         "probe_mesh_walk","probe_mesh_publish","probe_full_scene","probe_nested")
        capacity=0xc000 if name=="probe_full_scene" else 0x6000
        if name=="probe_full_scene":
            check(len(args)==3 and len(args[0])==104 and len(args[1])==960 and
                  len(args[2])==4+12*U32.unpack_from(args[2])[0],"full scene input size")
        check(len(args)<=4 and all(len(blob)<= (capacity if large and i==2 else 4096)
                                    for i, blob in enumerate(args)), "fixture memory limit")
        host = [ctypes.create_string_buffer(blob, len(blob)) for blob in args]
        result = getattr(dll, name)(*host)
        cpu.reg_write(UC_ARM64_REG_SP, STACK+0x10000)
        cpu.reg_write(UC_ARM64_REG_LR, RETURN)
        for i, blob in enumerate(args):
            addr = DATA+4096*i
            cpu.mem_write(addr, blob)
            cpu.reg_write(UC_ARM64_REG_X0+i, addr)
        cpu.emu_start(symbols[name], RETURN, count=2000000 if large else 100000)
        check(cpu.reg_read(UC_ARM64_REG_PC) == RETURN, "geometry instruction limit")
        check(ctypes.c_int(cpu.reg_read(UC_ARM64_REG_X0)).value == result, name+" status")
        for i, value in enumerate(host):
            check(value.raw == cpu.mem_read(DATA+4096*i, len(value)), name+" memory")
        return result, host

    def leaf(rows, point, expected, budget=2):
        check(1 <= len(rows) <= 32, "invalid node count")
        memory = U32.pack(len(rows))+b"".join(struct.pack("<9I", *row) for row in rows)
        status, data = invoke("probe_leaf", memory.ljust(4+32*36, b"\0"),
                              struct.pack("<3f", *point), U32.pack(budget), SENTINEL)
        check(status == (1 if expected > 0 else expected), f"leaf status: {point}")
        check(data[3].raw == (U32.pack(expected) if expected > 0 else SENTINEL),
              f"leaf mismatch: {point}")
        if expected >= 0:
            check(U32.unpack(data[2].raw)[0] == (0 if expected else budget-1),
                  "unexpected descent budget")

    def face(start, end, vector, limit, code, scalar, t, expected):
        packet = struct.pack("<12fI", *start, *end, *vector, limit, scalar, t, code)
        status, data = invoke("probe_face", packet, SENTINEL*9)
        if isinstance(expected, int):
            check(status == expected and data[1].raw == SENTINEL*9, "face rejection")
        else:
            check(status == 1 and data[1].raw == expected, "face result mismatch")

    def node(addr, lo, hi, children=0):
        return [addr, *struct.unpack("<6I", struct.pack("<6f", *lo, *hi)), children, 0]

    def traversal(delta, inv, point, extent, candidate, result):
        rows = [node(0x1000, (-extent,)*3, (extent,)*3, 0x3000),
                node(0x2000, (-1,)*3, (1,)*3)]
        for i in range(8):
            lo = [0 if i & (1 << j) else -extent for j in range(3)]
            hi = [extent if i & (1 << j) else 0 for j in range(3)]
            rows.append(node(0x3000+32*i, lo, hi))
        memory = U32.pack(len(rows))+b"".join(struct.pack("<9I", *row) for row in rows)
        packet = struct.pack("<10f", *delta, *inv, *point, 0.5)
        status, data = invoke("probe_traversal", memory.ljust(1156, b"\0"), packet,
                              U32.pack(2), SENTINEL*4)
        expected = struct.pack("<3fI", *candidate, result) if result else SENTINEL*4
        check(status == int(bool(result)) and data[3].raw == expected,
              f"002B1D88 differential: {delta=} {point=} {extent=} {result=:x}")
        check(data[2].raw == U32.pack(0 if result else 1), "traversal budget")

    check_candidate.run(invoke)
    check_traversal_exit.run(invoke)
    check_group_map.run(invoke)
    check_segment_box.main(invoke)
    check_local_segment.run(invoke)
    check_frame_timing.main(invoke)
    check_nested_receiver.run(invoke)
    check_broadphase_lists.run(invoke)
    check_mesh_face.run(invoke)
    check_mesh_walk.run(invoke)
    check_mesh_publication.replay(invoke,"scene-qdvpkuio",3463,0x11477f0)
    check_mesh_publication.full(invoke)
    check_pose_composition.main(invoke)
    check_owner_chain.main(invoke)
    check_impact_dispatch.native_transform(invoke)
    def step(dx,previous,flag,result,advance):
        rows = [node(0x1000,(-2,)*3,(2,)*3,0x3000),node(0x3000,(-2,)*3,(0,)*3),
                node(0x3020,(0,-2,-2),(2,0,0))]
        memory = U32.pack(3)+b"".join(struct.pack("<9I",*row) for row in rows)
        packet = struct.pack("<13f2I",dx,0,0,1/dx if dx else 0,0,0,-1,-1,-1,0.5,
                             dx-1 if dx else 1,-1,-1,previous,flag)
        for budget in (3,1):
            status,data = invoke("probe_walk_step",memory.ljust(1156,b"\0"),packet,
                                 U32.pack(budget),SENTINEL*2)
            failed = budget==1 and dx!=0.5
            expected = struct.pack("<2I",0x3000,0x3020) if advance and not failed else SENTINEL*2
            check(status == (-1 if failed else result) and data[3].raw == expected,
                  "joined traversal step")
            cost = 1 if dx==0.5 else 2 if dx==-2 else 3
            check(data[2].raw == U32.pack(max(0,budget-cost)), "step budget")
    check_traversal_helper.main(traversal,step)
    check_traversal_pair.replay(invoke, OUT/"scene-__ek4dfd", 0x011B9990,
                                0x011BD7FC, 0x011BDF8C, 6000)
    run_rejections(invoke)
    print("PASS Windows and emulated ARM64: traversal status, success point/leaf and miss sentinel")

    def leaf_entries(lower, upper, start, end, indices, expected,
                     child=0, count_override=None, table=0x2000):
        root = node(0x1000, lower, upper, child)
        root[8] = table
        count = len(indices) if count_override is None else count_override
        packed = [0x2000,
                  *struct.unpack("<6I", struct.pack("<6f", *lower, *upper)),
                  count | ((indices[0] if indices else 0) << 16)]
        tail = list(indices[1:])
        while len(tail) < 2:
            tail.append(0)
        packed.append(tail[0] | (tail[1] << 16))
        memory = U32.pack(2) + struct.pack("<9I", *root)
        memory += struct.pack("<9I", *packed)
        status, data = invoke("probe_leaf_entries",
                              memory.ljust(4+32*36, b"\0"),
                              struct.pack("<6f", *(start + end)),
                              SENTINEL * 16)
        if isinstance(expected, int):
            untouched = U32.pack(expected & 0xffffffff) + SENTINEL * 15
            check(status == expected and data[2].raw == untouched,
                  "leaf-entry rejection")
        else:
            expected_words = struct.pack("<2I", 1, len(expected))
            expected_words += struct.pack("<%dI" % len(expected), *expected)
            check(status == 1 and data[2].raw[:len(expected_words)] ==
                  expected_words, "leaf-entry result")

    check_leaf_gate.run(leaf_entries)
    leaf_entries((0,)*3, (1,)*3, (0,)*3, (1,)*3, [7], 0, table=0)
    leaf_entries((0,)*3, (1,)*3, (0,)*3, (1,)*3, [7], -1, table=0x2001)
    leaf_entries((float("nan"),0,0), (1,)*3, (0,)*3, (1,)*3, [], 0)
    leaf_entries((0,)*3, (1,)*3, (float("nan"),0,0), (1,)*3, [7], -1)
    leaf_entries((-1,-2,-3), (2,3,4), (-2,0,0), (4,0,0),
                 [2301,2313,2310], [2301,2313,2310])
    leaf_entries((-1,-1,-1), (1,1,1), (1,0,0), (2,0,0),
                 [7], [7])
    leaf_entries((-1,-1,-1), (1,1,1), (2,0,0), (3,0,0),
                 [7], 0)
    leaf_entries((-1,-1,-1), (1,1,1), (0,0,0), (1,1,1),
                 [7], 0, child=0x3000)
    leaf_entries((-1,-1,-1), (1,1,1), (0,0,0), (1,1,1),
                 [], 0)
    leaf_entries((-1,-1,-1), (1,1,1), (0,0,0), (1,1,1),
                 list(range(16)), -1, count_override=17)
    status, data = invoke("probe_leaf_entries_cap", SENTINEL * 2)
    check(status == -1 and data[0].raw[4:8] == SENTINEL,
          "leaf-entry internal 4096 cap")
    status, data = invoke("probe_leaf_entries_read_failure", SENTINEL * 4)
    expected = U32.pack(0xffffffff) + U32.pack(0xcafe) + U32.pack(0xdead) + U32.pack(0xbeef)
    check(status == -1 and data[0].raw == expected,
          "leaf-entry read failure must not partially publish")
    status, data = invoke("probe_leaf_entries_alias", SENTINEL * 2)
    check(status == 0 and data[0].raw == U32.pack(0xffffffff) * 2,
          "leaf-entry overlapping output spans")
    status, data = invoke("probe_leaf_entries_nonleaf_bad_table", SENTINEL * 4)
    expected = U32.pack(0) + U32.pack(0xcafe) + U32.pack(0xdead) + U32.pack(0xbeef)
    check(status == 0 and data[0].raw == expected,
          "non-leaf gate must not read leaf table")
    print("PASS Windows and emulated ARM64: leaf-table bounds, packed indices, "
          "touching entry, non-leaf gate, empty, cap rejection, atomic read failure "
          "output-alias rejection and non-leaf short circuit")

    ref = json.loads((OUT/"geometry-reference.json").read_text())
    root = node(0x1000, [-2]*3, [2]*3, 0x2000)
    rows = [root]
    for i in range(8):
        lo = [0 if i & (1 << j) else -2 for j in range(3)]
        rows.append(node(0x2000+32*i, lo, [v+2 for v in lo]))
    for row in ref["points"]:
        leaf(rows, row["point"], row["leaf"])
    for row in ref["faces"]:
        values = row["result"]
        vector = (0, 1, 0)
        expected = struct.pack("<8fI", *values[:3], *vector, *values[3:]) if values else 0
        face(row["start"], row["end"], vector, row["limit"], row["code"],
             -0.75, row["t"], expected)
    def indexed(codes, fourth, expected, addresses, first=3, bad=False):
        face_data = struct.pack("<3fI4H8x", 0, 1, 0, 0, first, 0, 2, fourth)
        vertices = b"".join(struct.pack("<3f", 0x2000+12*i, 2, -3) for i in range(5))
        if bad:
            vertices = struct.pack("<f", float("nan")) + vertices[4:]
        packet = U32.pack(3)
        for addr, block in ((0x1000, face_data), (0x2000, vertices[:32]), (0x2020, vertices[32:])):
            packet += U32.pack(addr) + block.ljust(32, b"\0")
        packet = packet.ljust(4+32*36, b"\0") + struct.pack("<2I28x", *codes)
        status, data = invoke("probe_indexed", packet, SENTINEL*9)
        calls, *seen = struct.unpack("<7I", data[0].raw[-28:])
        check(calls*3 == len(addresses) and seen[:3*calls] == addresses, "triangle order")
        if isinstance(expected, int):
            check(status == expected and data[1].raw == SENTINEL*9, "indexed rejection")
        else:
            check(status == 1 and data[1].raw == struct.pack("<8fI", *expected), "indexed hit")

    for row in ref["indexed"]:
        indexed(row["codes"], row["fourth"], row["result"] or 0, row["addresses"])
    abc = [0x2024, 0x2000, 0x2018]
    indexed([0, 0], 4, -1, [], first=5)
    indexed([0, 0], 4, -1, [], bad=True)
    indexed([5, 0], 5, -1, abc)
    indexed([4, 0], 4, -1, abc)
    indexed([5, 4], 4, -1, abc+[0x2024, 0x2018, 0x2030])
    indexed([1, 0], 65535, 0, abc)
    face_data = struct.pack("<3fI4H8x", 0, 1, 0, 0, 0, 1, 2, 3)
    vertices = b"".join(struct.pack("<3f", *v) for v in (
        (0, 0, 0), (1, 0, 0), (0, 0, -1), (2, 0, 2)
    ))
    packet = U32.pack(3)
    for addr, block in ((0x1000, face_data), (0x2000, vertices[:32]),
                        (0x2020, vertices[32:])):
        packet += U32.pack(addr) + block.ljust(32, b"\0")
    packet = packet.ljust(4+32*36, b"\0")
    status, data = invoke("probe_indexed_vector", packet, SENTINEL*9)
    expected = struct.pack("<8fI", 0.2, 0, -0.2, 0, 1, 0, 0.25, 3, 1)
    check(status == 1 and data[1].raw == expected,
          "asymmetric face through recovered vector adapter")
    print(f"PASS Windows and emulated ARM64: {len(ref['indexed'])} MIPS indexed faces, "
          "5 rejections, unused fourth index and vector adapter")
    origin = [0]*3
    for child in (0x1000, 0x2001, 0xffffff80, 0x3000):
        leaf([node(0x1000, [-1]*3, [1]*3, child)], origin, -1)
    leaf(rows, origin, -1, 1)
    leaf(rows, [float("nan"), 0, 0], -1)
    leaf([node(0x1000, [1]*3, [-1]*3)], origin, -1)
    for code, t in ((4, 0), (0, float("inf")), (0, -1), (0, 2)):
        face(origin, origin, origin, 2, code, 0, t, -1)
    print(f"PASS Windows and emulated ARM64: {len(ref['points'])} MIPS start cases, "
          f"{len(ref['faces'])} MIPS face cases, 11 rejection cases")

    def box(lower, upper, start, end, expected):
        packet = struct.pack("<12f", *lower, *upper, *start, *end)
        status, data = invoke("probe_box", packet, SENTINEL*5)
        if isinstance(expected, int):
            check(status == expected and data[1].raw == SENTINEL*5,
                  "box rejection")
        else:
            check(status == 1 and data[1].raw == struct.pack("<5f", *expected),
                  "box result")

    box((-1,-2,-3), (2,3,4), (-2,0,0), (4,0,0),
        (1/6,2/3,-1,0,0))
    box((-1,-1,-1), (1,1,1), (0,0,0), (0.5,0,0),
        (0,1,0,0,0))
    box((-1,-1,-1), (1,1,1), (0,2,0), (0,3,0), 0)
    box((-1,-1,-1), (1,1,1), (-2,0,0), (-2,0,0), 0)
    box((1,1,1), (-1,1,1), (0,0,0), (1,1,1), -1)
    box((-1,-1,-1), (1,1,1), (float("nan"),0,0), (1,1,1), -1)
    print("PASS Windows and emulated ARM64: segment/AABB slab entry, "
          "parallel miss, degenerate miss and malformed rejection")

    def broadphase(mode):
        packet = struct.pack("<3I48I", mode, 0, 0, *([0]*48))
        status, data = invoke("probe_broadphase", packet, SENTINEL*32)
        if mode == 0:
            expected = struct.pack("<15I", 1, 6, 6, 5,
                                   0, 1, 2, 3, 4, 0,
                                   0xa8, 0xa8, 0xb0, 0xb4, 0xa8)
            check(status == 1 and data[1].raw[:60] == expected,
                  "broadphase category order and predicate short circuit")
        elif mode == 1:
            expected = struct.pack("<15I", 0xffffffff, 0, 2, 2,
                                   0, 0, 0, 0, 0, 0,
                                   0xa8, 0xa8, 0, 0, 0)
            check(status == -1 and data[1].raw[:60] == expected,
                  "broadphase cycle budget")
        elif mode == 3:
            image = (OUT/"stage2.bin").read_bytes()
            pcs = (0x2bd688, 0x2bd748, 0x2bd814, 0x2bd8dc, 0x2bd9ac)
            slots = [struct.unpack_from("<H", image, pc-0x100000)[0] for pc in pcs]
            expected = struct.pack("<16I", 1, 6, 6, 6, 0, 1, 2, 3, 4, 0, *slots, slots[0])
            check(status == 1 and data[1].raw[:64] == expected, "all five EE slots")
        else:
            expected = struct.pack("<15I", 0xffffffff, 0, 0, 0,
                                   0, 0, 0, 0, 0, 0,
                                   0, 0, 0, 0, 0)
            check(status == -1 and data[1].raw[:60] == expected,
                  "broadphase unknown mask")

    broadphase(0)
    broadphase(1)
    broadphase(2)
    broadphase(3)
    print("PASS Windows and emulated ARM64: broadphase category order, "
          "predicate short circuit, cycle budget and unknown-mask rejection")

    # Optional: compare only with manually verified debugger stops.
    for arg in sys.argv[1:]:
        directory, sp, kind, value = arg.split(",")
        capture = json.loads((Path(directory)/"paused.json").read_text())
        q, = [f for f in capture["query_frames"] if f["query_sp"] == int(sp, 16)]
        def floats(words):
            return struct.unpack("<"+"f"*len(words), struct.pack("<"+"I"*len(words), *words))
        segment = floats(q["local"][1:7])
        if kind == "leaf":
            check(q["requested_pc"] == 0x2acb80, "requires initial leaf return")
            path = q["start_path"]
            leaf(path, segment[:3], int(value, 16), len(path))
        elif kind == "face":
            check(q["requested_pc"] == 0x2acddc and q["last_index"] == int(value, 16),
                  "requires accepted face before index publication")
            result = q["result"]
            expected = struct.pack("<9I", *result[1:9], result[10] & 255)
            face(segment[:3], segment[3:], floats(q["face_words"][:3]),
                 floats([q["caller_result"][7]])[0], 0, *floats(q["helper_scratch"][1:]),
                 expected)
        else:
            raise ValueError("use leaf or face")
        print(f"PASS {directory} {kind} {value} on both builds")

    import check_pair_consumer
    check_pair_consumer.run(invoke)


if __name__ == "__main__":
    run()
