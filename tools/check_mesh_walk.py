"""Synthetic inside-start mesh walks over two Y-adjacent octants."""
from struct import pack

from check_joined_ee import Fixture, sparse_blob
from check_segment_box import ROOT, Memory, bits, check, execute_words


def check_visit_words():
    """Run the actual bit test, delay-slot store and duplicate branch.
    Stop at fresh dispatch; feed an accepted callback return separately.
    """
    mem=Memory((ROOT/"analysis/stage2.bin").read_bytes())
    node, table, receiver, bitmap, result, sp=range(0x1000,0x7000,0x1000)
    mem.write(node+28,4,table)
    mem.write(receiver+128,4,bitmap)
    for face in (*range(16),2189,65535):
        byte=bitmap+(face>>3)
        mask=1<<(face&7)
        mem.write(table+26,2,face)
        mem.write(byte,1,255^mask)
        r=[0]*32
        r[17],r[19],r[20],r[29]=node,result,receiver,sp
        r[9]=1
        trace=execute_words(mem,r,0x2acd44,(0x2acda0,0x2ace34))
        check(trace[-1]==0x2acda0 and r[16]==face and mem.read(byte,1)==255,
              "fresh face must be marked before the callback")
        execute_words(mem,r,0x2acddc,(0x2ace34,))
        check(r[8]==1 and mem.read(result+36,2)==mem.read(sp+128,4)==face,
              "fresh winner publication")
        other=face^1
        for stored,retained,t,flag,want in (
            (face,face,1,0,1),(face,face,1.25,0,0),(other,face,0.5,0,0),
            (face,other,0.5,0,0),(face,0xffffffff,0.5,0,0),(other,other,0.5,1,1)):
            r[8],r[18]=flag,0
            mem.write(result+36,2,stored)
            mem.write(result+28,4,bits(t))
            mem.write(sp+128,4,retained)
            trace=execute_words(mem,r,0x2acd44,(0x2acda0,0x2ace34))
            check(trace[-1]==0x2ace34 and r[8]==want and mem.read(byte,1)==255,
                  f"duplicate face {face} {stored=} {retained=} {t=} {flag=}")
    print("PASS local EE: 18 fresh face marks/publications and 108 duplicate decisions")


def run(invoke):
    check_visit_words()
    mem = Fixture()
    receiver, root, children = 0xe00000, 0xf00000, 0xf00100
    faces, vertices = 0xf00200, 0xf00300
    mem.words(receiver+0x68, [vertices, faces])
    mem.words(receiver+0x7c, [root])
    mem.words(root, [bits(x) for x in (-4, -4, -4, 4, 4, 4)] + [children, 0])

    # Face 0 misses in X. Faces 1 and 2 coincide; face 3 is nearer.
    heights = (-1, -1, -1, -0.5)
    for i, y in enumerate(heights):
        x = 1 if i == 0 else -2
        mem.words(vertices+36*i, [bits(v) for v in (x, y, 0, x+3, y, 0, x, y, -3)])
        j = 3*i
        mem.words(faces+32*i, [0, bits(1), 0, 0, j | ((j+1) << 16), j+2, 0, 0])

    def leaf(index, low, high, entries, *, count=None):
        table = 0xf00400 + 64*index
        bounds = [bits(v) for v in (-4, low, -4, 0, high, 0)]
        mem.words(children+32*index, bounds+[0, table])
        mem.words(table, bounds)
        mem.write(table+0x18, 2, len(entries) if count is None else count)
        for i, face in enumerate(entries):
            mem.write(table+0x1a+2*i, 2, face)

    def case(name, upper, lower, want, *, hit=None, limit=1, budget=64,
             end=-2, bias=0.125, upper_count=None, lower_count=None):
        leaf(2, 0, 4, upper, count=upper_count)
        leaf(0, -4, 0, lower, count=lower_count)
        blob = sparse_blob(mem)
        packet = pack("<4I8f", receiver, len(heights), 3*len(heights), budget,
                      -1, 2, -1, -1, end, -1, limit, bias)
        sentinel = b"\xcd"*52
        expected = sentinel
        if hit is not None:
            face, fresh, duplicates = hit
            y = heights[face]
            expected = pack("<8f5I", -1, y, -1, 0, 1, 0, (2-y)/(2-end), y-end,
                            1, face, 2, fresh, duplicates)
        status, data = invoke("probe_mesh_walk", packet, sentinel, blob)
        check(status == want and [b.raw for b in data] == [packet, expected, blob],
              f"mesh walk {name}: {status=} {want=}")

    # Retain the upper leaf's hit until the walk reaches its point below Y=0.
    case("duplicate winner and miss", [0, 1], [1, 0], 1, hit=(1, 2, 2))
    case("nearer second leaf", [1], [1, 3], 1, hit=(3, 2, 1))
    case("equal fraction replaces", [0], [2, 1, 2], 1, hit=(1, 3, 1))
    case("inclusive limit", [0], [1, 3], 1, limit=0.625, hit=(3, 3, 0))
    case("below limit threshold", [0], [1, 3], 0, limit=0.5)
    case("duplicate miss", [0], [0], 0)
    case("descent exhausted", [1], [1], -1, budget=1)
    # Root, upper child and first entry consume all three units.
    case("duplicate exhausted", [1, 1], [1], -1, budget=3)
    case("late invalid index", [1], [1, 3, len(heights)], -1)
    # End outside the root: exactly six units can only succeed if the
    # winning duplicate reactivates the accepted-point shortcut.
    case("duplicate shortcut", [1], [1], 1, end=-6, budget=6, hit=(1,1,1))
    case("no duplicate requires walker", [1], [0], -1, end=-6, budget=6)
    case("retain on walker zero", [1], [0], 1, end=-6, budget=7, hit=(1,2,0))
    # Independent exact/one-short boundary for a fresh nearer lower-leaf hit.
    case("fresh entry budget exact", [1], [1, 3], 1, budget=7, hit=(3,2,1))
    case("fresh entry budget one short", [1], [1, 3], -1, budget=6)
    # The repeated face is charged as a lower-leaf entry, and its duplicate
    # callback permits the accepted-point shortcut with exactly six units.
    case("duplicate shortcut one short", [1], [1], -1, end=-6, budget=5)
    case("malformed leaf count", [1], [1], -1, budget=129, upper_count=129)
    case("repeat cancels earlier hit", [1], [1], 0, bias=-0.125)
    print("PASS mesh walk: two octants, duplicates, ties, limits, budget boundaries and atomic failures")
