"""Stage bounded source indices and compare all four lists on Windows and ARM64."""
import json
from struct import pack, unpack

from check_assets_arm import ROOT, check
import check_joined_ee

END = 65535


def live(invoke):
    # PC 002BD528 -> 002BF2F8. Register inputs and returned v0 transcribed
    # from arguments-1/2.png and registers-1/2.png in this private run.
    folder = ROOT/"analysis/scene-5up5fbkk"
    first, last = (json.loads((folder/name).read_text()) for name in ("first-stop.json","paused.json"))
    for stop in (first, last):
        state = stop["values"]
        check(state["counter"] == state["counter_end"] == 6000 and
              state["manager"] == 0xdcd0b0, "enumeration pairing")
    a, b = first["enumeration"], last["enumeration"]
    segment = a["stacks"]["01F7F670"]
    check(segment == b["stacks"]["01F7F670"], "changed query inputs")
    check([g["row"] for g in a["groups"]] == [2,33,42] and len(a["sources"]) == 17,
          "captured descriptor map")
    check(all(not out["indices"] for out in a["outputs"]), "initial counts")
    check([{**out, "indices": []} for out in b["outputs"]] == a["outputs"], "output metadata")
    rows = []
    for key, src in a["sources"].items():
        field, index = map(int, key.split(":"))
        channel = (0x34,0x44,0x54,0x20).index(field)
        check(src["addr"] == src["base"] + index*(704 if not channel else 12), "source address")
        obj = src["obj"]
        data = a["objects"][str(obj)]
        body, header = data["body"], data["header"]
        nodes = [(obj,body[:8]), (obj+32,body[8:]), (body[1],header), (header[3]+32,data["local"])]
        blob = pack("<I", 4)+b"".join(pack("<9I", base,*words) for base, words in nodes)
        status, _ = invoke("probe_candidate", blob.ljust(1156,b"\0"),
                           pack("<4I", obj,0,0x10200f,0xffffffff), pack("<6I", *segment[1:]))
        check(status in (0,1), f"candidate read failed: {key}")
        rows.append((channel,index,src["next"],obj,status))
    expected = [out["indices"] for out in b["outputs"]]
    check(expected == [[],[],[],[154,155,164]] and b["total"] == 3 and b["flag"] == 1,
          "captured enumeration result")
    compare(invoke, [g["entries"] for g in a["groups"]], rows, expected, 15,
            capacities=[o["cap"] for o in a["outputs"]])
    print("PASS scene-5up5fbkk: 17 sources, four ordered output lists, total 3 and flag 1")


def compare(invoke, heads, rows, expected, mask=15, budget=512, capacities=(128,)*4, geometry=None):
    check(len(heads) <= 75 and len(rows) <= 128, "list fixture bounds")
    packet = (pack("<8I", len(heads), mask, budget, len(rows), *capacities)
              + b"".join(pack("<5H", *h) for h in heads).ljust(752, b"\0")
              + b"".join(pack("<5I", *r) for r in rows).ljust(2560, b"\0"))
    sentinel = [0xdead]*517
    out = pack("<517H", *sentinel)
    if geometry is None:
        status, data = invoke("probe_lists", packet, out)
    else:
        check(len(geometry) == 68+132*len(rows), "joined payload")
        blob = geometry.ljust(68+132*128, b"\0")
        status, data = invoke("probe_joined", packet, out, blob)
        check(data[2].raw == blob, "changed geometry input")
    result = -1
    if expected is not None:
        counts = list(map(len, expected))
        sentinel[:4] = counts
        sentinel[516] = sum(counts)
        result = int(any(counts))
        for i, indices in enumerate(expected):
            start = 4+128*i
            sentinel[start:start+len(indices)] = indices
    check(data[0].raw == packet and status == result and data[1].raw == pack("<517H", *sentinel),
          f"list comparison failed: {status=} {result=} {mask=}")


def replay_return(invoke, name, tick, sp, excluded, mask1, mask2, expected, *, paired=False):
    """Use reviewed registers and the saved query at return; prefer entry sources."""
    snapshot = json.loads((ROOT/"analysis"/name/"paused.json").read_text())
    state = snapshot["values"]
    check(state["counter"] == state["counter_end"] == tick and
          state["manager"] == 0xdcd0b0, "return clock or manager")
    e = returned = snapshot["enumeration"]
    frame = returned["frames"][sp]
    check(frame["mask"] == 15, "reviewed category mask")
    label = "return only"
    if paired:
        first = json.loads((ROOT/"analysis"/name/"first-stop.json").read_text())
        check(first["values"] == state, "paired state")
        e = first["enumeration"]
        check(all(e[k] == returned[k] for k in ("grid","pools")), "changed manager")
        check(e["outputs"] == [{**o,"indices":[]} for o in returned["outputs"]], "initial lists")
        if sp in e["stacks"]:
            check(e["stacks"][sp][1:] == frame["packet"][1:], "changed endpoints")
            label = "paired endpoints"
        else:
            check(name == "scene-ue658r1x", "missing entry endpoints")
            label = "paired sources, return endpoints"
        if name in ("scene-abwt5i__", "scene-8_uvrzi8", "scene-twsng4ji"):
            check(e["size"] == 84 and e["other_heads"] == {"68":{}, "84":{}},
                  "unexpected +44/+54 descriptor heads in rows 2..83")
        if name in ("scene-8_uvrzi8","scene-twsng4ji"):
            check(all(0 < src["link"] <= 0x2000000-4 and not src["link"]%4
                      for key,src in e["sources"].items() if key.startswith("52:")),
                  "missing captured record link")
        if name == "scene-twsng4ji":
            directions = [0]*18
            for i in range(6):
                directions[3*i+i//2] = 0xbf800000 if i%2 else 0x3f800000
            check(e["directions"] == returned["directions"] == directions, "live 0074F428 directions")
        count,rows = (17,[2,33,42]) if name=="scene-twsng4ji" else (35,[2,33,34,42,43])
        check(len(e["sources"]) == count and [g["row"] for g in e["groups"]] == rows,
              "reviewed entry descriptors")
    if "grid" in e:
        grid = e["grid"]
        packet = pack("<10I", *grid[:2], *grid[3:], *frame["packet"][1:])
        count, result = invoke("probe_groups", packet, b"\xcd"*300)
        check(count == len(e["groups"]) and 0<count<=75, "live grid count")
        check(list(unpack("<75I", result[1].raw)[:count]) == [g["row"] for g in e["groups"]],
              "live descriptor map")
    fields = (52,68,84,32)
    pools = [e["pools"][str(field)] for field in fields]
    geometry = pack("<17I", *(p["base"] for p in pools), *(p["capacity"] for p in pools),
                    excluded, mask1, mask2, *frame["packet"][1:])
    rows = []
    for key, src in e["sources"].items():
        field, index = map(int, key.split(":"))
        channel = fields.index(field)
        obj = src["obj"]
        data = e["objects"][str(obj)]
        check(data["local"] is not None or not data["header"][3], "uncaptured shape")
        check(src["base"] == pools[channel]["base"] and
              pools[channel]["stride"] == (704 if channel == 0 else 12), "pool metadata")
        geometry += pack("<33I", src["addr"], *data["body"], *data["header"],
                         *(data["local"] or [0]*8))
        # Deliberately invalid cached decision: the joined path must compute it.
        rows.append((channel,index,src["next"],obj,0xffffffff))
    total = sum(map(len, expected))
    check([o["indices"] for o in returned["outputs"]] == expected and
          returned["total"] == total and returned["flag"] == int(total!=0), "return output")
    compare(invoke, [g["entries"] for g in e["groups"]], rows, expected, frame["mask"],
            capacities=[o["cap"] for o in e["outputs"]], geometry=geometry)
    visits,overlaps = check_joined_ee.replay(invoke,e,state["manager"],frame,excluded,mask1,mask2,expected)
    check(visits == len(rows) and total <= overlaps <= visits, "EE predicate coverage")
    print(f"PASS {name}: EE/Windows/ARM64 ({label}), {visits} visits, {overlaps} overlaps tested, {total} accepted")


def joined_cases(invoke):
    bases = (0x100000,0x200000,0x300000,0x400000)
    heads = [(1,2,3,4,5)]
    inputs = []
    for i, (c, idx) in enumerate(((0,1),(0,4),(1,2),(2,3),(3,5))):
        body = pack("<4I12f", 0,0x600000,0,0, 1,0,0,0,1,0,0,0,1,0,0,0)
        header = pack("<8I", 0,0,0,0x700000,16,32,0,0)
        local = pack("<8f", 0,2 if i==1 else 0,0,0,0,0,1,0)
        address = bases[c]+idx*(704 if c==0 else 12)
        inputs.append(((c,idx,END,0x500000+i*64,0xffffffff), pack("<I", address)+body+header+local))
    rows = [r for r,_ in inputs]
    def test(expected, caps=(5,3,4,6), base=bases, payload=None):
        geometry = pack("<11I6f", *base,*caps,0,16,32,-1,0,0,1,0,0)
        geometry += payload if payload is not None else b"".join(v for _,v in inputs)
        compare(invoke, heads, rows, expected, geometry=geometry)
    test([[1],[2],[3],[5]])
    for channel, cap in enumerate((5,3,4,6)):
        caps = [5,3,4,6]
        caps[channel] = cap-1
        test(None, caps)
    test(None, base=(*bases[:3],0x1fffffc))
    test(None, payload=b"".join(v for _,v in inputs)[:-132]+pack("<I",0x400030)+inputs[-1][1][4:])
    raw = b"".join(v for _,v in inputs)
    test(None, payload=raw[:80]+pack("<I",0x2000000)+raw[84:])
    test([[1],[2],[3],[]], payload=raw[:-52]+pack("<II",0x2000000,0)+raw[-44:])
    print("PASS joined walk: four pools, mask before shape, seven atomic boundary failures")


def run(invoke):
    heads = [(1, 2, 3, 4, 5)]
    rows = [(0,1,END,0x1000,1), (0,4,END,0x1100,1), (1,2,END,0x1200,1),
            (2,3,END,0x1300,1), (3,5,END,0x1400,1)]
    for mask in range(16):
        expected = [indices if mask & bit else [] for bit, indices in
                    ((2,[1,4]), (4,[2]), (8,[3]), (1,[5]))]
        compare(invoke, heads, rows, expected, mask)
    compare(invoke, heads, rows, None, budget=4)
    compare(invoke, heads, rows, None, capacities=(1,128,128,128))
    compare(invoke, heads, rows, None, capacities=(128,128,128,129))
    compare(invoke, heads, rows[:-1], None)
    compare(invoke, heads, rows+rows[-1:], None)
    compare(invoke, heads, rows[:-1]+[(3,5,5,0x1400,1)], None, budget=7)
    compare(invoke, heads, rows[:-1]+[(3,5,END,0x1400,0xffffffff)], None)
    print("PASS 16 native list masks and 7 atomic rejection cases on Windows/emulated ARM64")
    compare(invoke, [(END,)*5]*74+heads, rows, [[1,4],[2],[3],[5]])
    packet = pack("<I",76).ljust(3344,b"\0")
    status, data = invoke("probe_lists", packet, b"\xcd"*1034)
    check(status == -1 and data[1].raw == b"\xcd"*1034, "oversized group count")
    joined_cases(invoke)
    check_joined_ee.synthetic(invoke)
    live(invoke)
    replay_return(invoke, "scene-ow37233x", 4800, "01F7F600", 0, 0xc10f, 0xffffffff,
                  [[183],[],[],[154,155,164,158,159,169]])
    replay_return(invoke, "scene-ue658r1x", 4800, "01F7F520", 0, 0x800f, 0xffffffff,
                  [[],[],[],[154,155,164,169]], paired=True)
    replay_return(invoke, "scene-abwt5i__", 4800, "01F7F520", 0, 0x800f, 0xffffffff,
                  [[],[],[],[154,155,164,169]], paired=True)
    replay_return(invoke, "scene-8_uvrzi8", 4800, "01F7F600", 0, 0xc10f, 0xffffffff,
                  [[183],[],[],[154,155,164,158,159,169]], paired=True)
    replay_return(invoke, "scene-twsng4ji", 6000, "01F7F670", 0, 0x10200f, 0xffffffff,
                  [[],[],[],[154,155,164]], paired=True)
