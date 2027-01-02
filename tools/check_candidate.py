"""Compare test-only +108 geometry with local 002842F0 and exact integer distances."""
import json
from random import Random
from struct import pack

from check_segment_box import ROOT, RETURN, Memory, bits, check, execute_words, value
from check_broadphase_loop import execute


def live(invoke, folder, tick, sp, obj, shape, masks, excluded, expected, paired=False):
    """Registers transcribed from the reviewed arguments/registers screenshots."""
    def frame(name):
        state = json.loads((ROOT/"analysis"/folder/name).read_text())
        values = state["values"]
        check(values["counter"] == values["counter_end"] == tick, "predicate clock")
        row, = [f for f in state["predicate"] if f["sp"] == sp]
        check(row["manager"] == values["manager"] and row["query_ra"] == 0x2bf2f8,
              "predicate owner")
        check(row["obj"] == obj and row["shape"] == shape and row["body"][1] == row["holder"]
              and row["header"][3] == shape, "predicate links")
        check(len(row["outputs"]) == 4 and all(cap == 128 and count <= cap and ptr % 2 == 0
              and 0x100000 <= ptr <= 0x2000000-2*cap for cap, count, ptr in row["outputs"]),
              "predicate output metadata")
        return row

    f = frame("paused.json")
    check(f["ra"] == 0x2bd990 and f["body"][4:] ==
          [bits(x) for x in (1,0,0,0,1,0,0,0,1,0,0,0)] and f["center"] == f["local"][:3],
          "captured identity transform")
    if paired:
        before = frame("first-stop.json")
        check({**before, "center": f["center"]} == f, "changed predicate inputs")
    compare_live_predicate(invoke, f, masks, excluded, expected)
    print(f"PASS {folder}: live/EE/Windows/emulated ARM64 predicate {expected}, source RA {f['ra']:08X}")


def compare_live_predicate(invoke, f, masks, excluded, expected):
    obj, shape = f["obj"], f["shape"]
    image = (ROOT/"analysis/stage2.bin").read_bytes()
    mem = Memory(image)
    r = [0]*32
    r[4:7] = [0x4000, 0x5000, 0x500c]
    r[29], r[31] = 0x7ff000, RETURN
    for base, words in ((0x4000, f["center"]), (0x5000, f["segment"])):
        for i, word in enumerate(words):
            mem.write(base+4*i, 4, word)
    radius = value(f["local"][6])
    execute_words(mem, r, 0x2842f0, f12=radius*radius)
    check(r[2] == expected, "captured EE overlap")
    rows = [(obj, f["body"][:8]), (obj+32, f["body"][8:]),
            (f["holder"], f["header"]), (shape+32, f["local"])]
    blob = pack("<I", len(rows))+b"".join(pack("<9I", a, *words) for a, words in rows)
    args = (blob.ljust(1156, b"\0"), pack("<4I", obj, excluded, *masks), pack("<6I", *f["segment"]))
    status, buffers = invoke("probe_candidate", *args)
    check(status == expected and tuple(b.raw for b in buffers) == args, "live candidate replay")


def source_control(invoke):
    # Reviewed call/return PCs 002BD988/002BD990, SP 01F7F430, s2=0.
    # This is the +20 control; its predicate has not yet appended any output.
    folder = ROOT/"analysis/scene-lv5gax64"
    if not folder.exists():
        print("SKIP optional source control scene-lv5gax64")
        return
    before, after = (json.loads((folder/name).read_text())
                     for name in ("first-stop.json", "paused.json"))
    state = before["values"]
    check(state == after["values"] and state["manager"] == 0xdcd0b0 and
          state["counter"] == state["counter_end"] == before["source_control_after"] ==
          after["source_control_after"] == 7480, "source control clock/manager")
    e = before["enumeration"]
    check(e == after["enumeration"] and e["other_heads"] == {"68": {}, "84": {}} and
          e["size"] == 84 and not any(o["indices"] for o in e["outputs"]),
          "source control manager snapshot")
    check(e["groups"][0] == {"row": 2, "entries": [0xffff]*4+[154]} and
          len(e["sources"]) == 8, "source control group")
    pool, source = e["pools"]["32"], e["sources"]["32:154"]
    check(pool["stride"] == 12 and 154 < pool["capacity"] and
          pool["base"] == source["base"] and
          pool["base"] + 154*12 == source["addr"] == 0xdcedb8 and
          source["obj"] == 0x14fc070, "source control s0/a3")
    # a1=01F7F4A4, a2=01F7F4B0, t0=0, t1=0008100F, t2=FFFFFFFF.
    query = e["frames"]["01F7F4A0"]
    obj = source["obj"]
    data = e["objects"][str(obj)]
    check(query["mask"] == 15 and data["body"][4:] ==
          [bits(x) for x in (1,0,0,0,1,0,0,0,1,0,0,0)] and
          data["header"][3] == 0x11961a0, "source control shape")
    f = dict(data, obj=obj, holder=data["body"][1], shape=data["header"][3],
             segment=query["packet"][1:], center=data["local"][:3])
    compare_live_predicate(invoke, f, (0x8100f, 0xffffffff), 0, 1)
    print("PASS scene-lv5gax64: +20 source 154, live/EE/Windows/emulated ARM64 predicate 1")


def run(invoke):
    source_control(invoke)
    mem = Memory((ROOT/"analysis/stage2.bin").read_bytes())
    rng = Random(0x2842F0)
    paths = set()
    obj, holder, shape = 0x1000, 0x2000, 0x3004
    args = pack("<4I", obj, 0, 0x10, 0x80000000)

    def probe(rows, segment, expected, params=args):
        blob = pack("<I", len(rows)) + b"".join(pack("<I", a)+v for a, v in rows)
        inputs = (blob.ljust(1156, b"\0"), params, pack("<6f", *segment))
        status, buffers = invoke("probe_candidate", *inputs)
        check(status == expected and tuple(b.raw for b in buffers) == inputs,
              f"candidate {segment}: {status} != {expected}")

    def case(start, end, radius, point, matrix):
        center = [matrix[9+i]+sum(point[j]*matrix[3*j+i] for j in range(3))
                  for i in range(3)]
        # Exact projection, clamped to the segment. Cross-multiply to avoid division.
        delta = [y-x for x, y in zip(start, end)]
        offset = [y-x for x, y in zip(start, center)]
        denom = sum(x*x for x in delta) or 1
        num = min(denom, max(0, sum(x*y for x, y in zip(delta, offset))))
        distance = sum((x*denom-y*num)**2 for x, y in zip(offset, delta))
        expected = int(distance <= (radius*denom)**2)
        r = [0]*32
        r[4:7] = [0x4000, 0x5000, 0x6000]
        r[29], r[31] = 0x7ff000, RETURN
        for addr, vec in zip(r[4:7], (center, start, end)):
            for i, x in enumerate(vec):
                mem.write(addr+4*i, 4, bits(x))
        trace = execute_words(mem, r, 0x2842f0, f12=radius*radius)
        check(r[2] == expected and r[29] == 0x7ff000, "EE segment/sphere result")
        for pc in (0x284384, 0x2843b8, 0x284400):
            if pc in trace:
                paths.add((pc, expected))
        body = pack("<4I12f", 0, holder, 0, 0, *matrix)
        rows = [(obj, body[:32]), (obj+32, body[32:]),
                (holder, pack("<8I", 0, 0, 0, shape, 0x10, 0x80000000, 0, 0)),
                (shape+32, pack("<8f", *point, 0, 0, 0, radius, 0))]
        probe(rows, start+end, expected)
        return rows

    identity = (1,0,0, 0,1,0, 0,0,1, 0,0,0)
    for a, b in ((0, 0), (0, 3), (-3, 0), (-3, 3), (3, -3)):
        for y in (0, 1, 2):
            rows = case((a,y,0), (b,y,0), 1, (0,0,0), identity)
    zero = (0,)*6
    probe([], zero, 0, pack("<4I", obj, obj, 0, 0))
    for masks in ((15, 0xffffffff), (0xffffffff, 15)):
        probe(rows, zero, 0, pack("<4I", obj, 0, *masks))
    for i in range(4):
        probe(rows[:i]+rows[i+1:], zero, -1)
    for base in (0, obj+4, obj+1, 0xfffffff0):
        probe(rows+[(base, bytes(32))], zero, -1)
    for invalid in (float("inf"), float("nan"), 1e30):
        probe(rows, (invalid,0,0,0,0,0), -1)
        probe(rows[:3]+[(shape+32, pack("<8f", 0,0,0,0,0,0,invalid,0))], zero, -1)
    # Execute the actual mask helper. A zero first intersection must skip
    # the second load; a zero second intersection must skip the shape.
    image = (ROOT/"analysis/stage2.bin").read_bytes()
    for lane in (0, 1):
        for i in range(32):
            flags = [0xffffffff, 0xffffffff]
            flags[lane] = 1 << i
            masks = [0xffffffff, 0xffffffff]
            cells = {(holder+16, 4): flags[0]}
            if lane or i >= 4:
                cells[holder+20, 4] = flags[1]
            result = execute(image, cells, 0, None, 0, entry=0x2b5520,
                             args=tuple(masks), receiver=holder)[2]
            check(result == int(i >= 4), "EE mask gate")
            gate = (holder, pack("<8I", 0,0,0,shape,*flags,0,0))
            probe(rows[:2]+[gate]+(rows[3:] if result else []), zero, result,
                  pack("<4I", obj, 0, *masks))
    def vector(size, bound):
        return tuple(rng.randint(-bound, bound) for _ in range(size))
    for _ in range(512):
        case(vector(3, 8), vector(3, 8), rng.randint(-7, 7), vector(3, 2),
             vector(12, 2))
    check(len(paths) == 6, "missing endpoint/interior outcome")
    print("PASS 527 segment/sphere cases: EE, exact integer, transformed Windows/emulated ARM64; 64 EE mask cases, 17 gate/error cases")
    live(invoke, "scene-6cqgcyby", 6000, 0x1f7f5c0, 0x14fc070, 0x11961a0,
         (0x10200f, 0xffffffff), 0, 1, paired=True)
    live(invoke, "scene-9jiz3qcm", 6000, 0x1f7f5c0, 0x14fbeb0, 0x1176120,
         (0x10200f, 0xffffffff), 0, 0)
