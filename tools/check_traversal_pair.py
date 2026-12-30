"""Replay a reviewed pair of private debugger stops, using only captured nodes."""
import json
import struct

from check_segment_box import ROOT, RETURN, Memory, check, execute_words


def replay(invoke, folder, root, current, expected, tick):
    # PCs, argument registers and v0 require manual review of the two images.
    first, last = (json.loads((folder/name).read_text())
                   for name in ("first-stop.json", "paused.json"))
    sp = 0x1F7F550
    packets = []
    for stop in (first, last):
        pair = stop["pair"]
        check((pair["assumed_sp"], pair["assumed_root"], pair["current"]) ==
              (sp, root, current), "pair addresses")
        check(stop["values"]["counter"] == stop["values"]["counter_end"] == tick,
              "pair clock")
        stack = stop["traversal_stacks"]["01F7F5A0"]
        check(stack["helper_sp"] == sp, "pair SP")
        words = stack["words"]
        packets.append(words[:3]+words[4:7]+words[8:11]+[pair["bias"]])
    check(packets[0] == packets[1] and first["pair"]["retained"] == last["pair"]["retained"],
          "pair input changed")
    nodes = {int(k): v for k, v in first["candidate_tree"]["rows"].items()}
    used = dict.fromkeys((root, current))

    class Capture(Memory):
        def read(self, address, width):
            if address >= 0x800000 and not sp-256 <= address < sp+128:
                for base in (address-4*i for i in range(8)):
                    if base in nodes:
                        check(width == 4, "node read width")
                        used[base] = None
                        return nodes[base][(address-base)//4]
                raise ValueError(f"uncaptured node access {address:08X}")
            return super().read(address, width)

    mem = Capture((ROOT/"analysis/stage2.bin").read_bytes())
    mem.ram.extend(bytes(0x2000000-len(mem.ram)))
    check(mem.read(0x4f7ee0, 4) == packets[0][-1], "pair bias")
    for i, word in enumerate(packets[0][:9]):
        mem.write(sp+16*(i//3)+4*(i%3), 4, word)
    r = [0]*32
    r[4:9] = [root, current, sp, sp+16, sp+32]
    r[29], r[31] = sp, RETURN
    execute_words(mem, r, 0x2b1d88)
    check(r[2] == expected, f"pair EE returned {r[2]:08X}, expected {expected:08X}")
    check(len(used) <= 32, "pair node budget")
    candidate = [mem.read(sp-80+i*4, 4) for i in range(3)]
    if "scratch" in last["pair"]:
        check(candidate == last["pair"]["scratch"], "pair scratch words")
    rows = struct.pack("<I", len(used))+b"".join(struct.pack("<9I", a, *nodes[a]) for a in used)
    sentinel = struct.pack("<I", 0xdeadbeef)*4
    status, data = invoke("probe_traversal", rows.ljust(1156, b"\0"),
                          struct.pack("<10I", *packets[0]), struct.pack("<I", 32), sentinel)
    wanted = struct.pack("<4I", *candidate, expected) if expected else sentinel
    check(status == int(bool(expected)) and data[3].raw == wanted, "paired traversal mismatch")
    print(f"PASS paired traversal tick {tick}, {len(used)} rows, live/EE/Windows/emulated ARM64 v0={expected:08X}")
