"""Replay a private traversal exit pair using manually reviewed debugger registers."""
import argparse
import json
from pathlib import Path
from struct import pack

from check_segment_box import ROOT, Memory, check, execute_words


def frame_at(stop, sp):
    # The first zero capture predates the explicit 01F7F4E0 window. Its
    # three relevant words all fall inside other contiguous stack reads.
    words = {}
    for window in stop["traversal_stacks"].values():
        for i, value in enumerate(window["words"][:32]):
            addr = window["helper_sp"] + 4*i
            check(words.setdefault(addr, value) == value, "stack overlap mismatch")
    frame = stop["exit_windows"].get(f"{sp:08X}", {})
    fields = {}
    for name, offset in (("current", 132), ("retained", 136), ("saved_ra", 264)):
        if sp + offset in words:
            fields[name] = words[sp + offset]
            check(name not in frame or frame[name] == fields[name], "stack slot mismatch")
        else:
            check(name in frame, f"missing {name} for SP {sp:08X}")
            fields[name] = frame[name]
    return fields


def replay(folder, tick, pc, sp, ra, previous, candidate, current, result):
    # Verify both PCs, SP, RA, s0 and the candidate/result in the images first.
    # PINE reads memory only. An enabled breakpoint is no proof of its PC.
    first, last = (json.loads((folder / name).read_text())
                   for name in ("first-stop.json", "paused.json"))
    ticks = {stop["values"][key] for stop in (first, last)
             for key in ("counter", "counter_end")}
    check(ticks == {tick}, "clock mismatch")
    frame = frame_at(first, sp)
    check(frame == frame_at(last, sp), "frame mismatch")
    check(first["traversal_stacks"] == last["traversal_stacks"], "stack changed")
    flag = frame["retained"]
    check(current == frame["current"] != 0 and flag in (0, 1), "invalid current or retained")
    check(pc in (0x2ace8c, 0x2ace90), "unexpected first PC")
    check(ra in (0x2ace68, 0x2ace8c), "unexpected RA")
    check(ra != 0x2ace68 or (pc == 0x2ace90 and candidate == 0), "invalid shortcut")
    mem = Memory((ROOT / "analysis/stage2.bin").read_bytes())
    mem.ram.extend(bytes(0x2000000 - len(mem.ram)))
    mem.write(sp + 132, 4, current)
    mem.write(sp + 136, 4, flag)
    r = [0] * 32
    r[16], r[29], r[31] = previous, sp, ra
    if pc == 0x2ace8c:
        r[2], r[17] = candidate, current
    else:
        r[17] = candidate
    trace = execute_words(mem, r, pc, (0x2aceb8, 0x2acc70))
    check(trace[-1] == 0x2aceb8, "continued instead of exiting")
    check((r[2], r[3], r[16], r[17]) == (result, current, previous, candidate),
          "exit register mismatch")
    print(f"PASS tick {tick} current={current:08X} retained={flag} v0={result} "
          + " ".join(f"{pc:08X}" for pc in trace))
    return flag


def accepted_inside(invoke):
    # Reviewed a0/a1, SP, ra=002ACE4C, first and last v0=1; last PC=002ACEB8.
    folder = ROOT/"analysis/scene-oidawej3"
    first,last = (json.loads((folder/n).read_text()) for n in ("first-stop.json","paused.json"))
    sp,node,point = 0x1f7f400,0x118c644,0x1f7f564
    for stop in (first,last):
        state = stop["values"]
        check(state["counter"] == state["counter_end"] == 4800, "inside clock")
        window = stop["exit_windows"]["01F7F400"]
        check(window["retained"] == 1 and window["saved_ra"] == 0x2bf52c, "inside frame")
    check(first["inside_inputs"] == last["inside_inputs"], "inside inputs changed")
    box,xyz = (first["inside_inputs"][f"{a:08X}"] for a in (node,point))
    mem = Memory((ROOT/"analysis/stage2.bin").read_bytes())
    mem.ram.extend(bytes(0x2000000-len(mem.ram)))
    for addr,words in ((node,box),(point,xyz)):
        for i,word in enumerate(words):
            mem.write(addr+4*i,4,word)
    r = [0]*32
    r[17],r[19],r[29] = node,point-4,sp
    r[8] = 1  # accepted face; CE38 delay slot prepares the retained value
    trace = execute_words(mem,r,0x2ace34,(0x2aceb8,0x2ace54))
    check(trace[-1]==0x2aceb8 and 0x2b1438 in trace and r[2]==1 and
          r[31]==0x2ace4c and mem.read(sp+136,4)==1, "accepted point exit")
    blob = pack("<10I",1,node,*box).ljust(1156,b"\0")
    status,data = invoke("probe_leaf",blob,pack("<3I",*xyz),pack("<I",1),b"\xcd"*4)
    check(status==1 and data[3].raw==pack("<I",node), "accepted leaf")
    print("PASS scene-oidawej3: live accepted-point exit 1, EE branch and Windows/ARM64 inclusion")


def run(invoke):
    accepted_inside(invoke)
    def native(prev,current,candidate,flag,result,advance=False):
        blob = pack("<4I",prev,current,candidate,flag)
        sentinel = b"\xcd"*8
        status,data = invoke("probe_walk_decision",blob,sentinel)
        check(status == result and data[0].raw == blob and
              data[1].raw == (pack("<2I",current,candidate) if advance else sentinel),
              "native caller decision")
    for folder,tick,pc,sp,ra,prev,current in (
            ("scene-j01_kg3j",6000,0x2ace8c,0x1f7f4e0,0x2ace8c,0x11b9b30,0x11b9b70),
            ("scene-f9m53dcf",7500,0x2ace90,0x1f7f550,0x2ace68,0x11bd7fc,0x11bdf8c)):
        flag = replay(ROOT/"analysis"/folder,tick,pc,sp,ra,prev,0,current,0)
        native(prev,current,0,flag,0)
    mem = Memory((ROOT/"analysis/stage2.bin").read_bytes())
    sp,current = 0x700000,0x20000
    for prev in (0,0x10000):
        for flag in (0,1):
            for candidate in (0,0x10000,current,0x30000):
                mem.write(sp+132,4,current)
                mem.write(sp+136,4,flag)
                r = [0]*32
                r[16],r[17],r[29] = prev,candidate,sp
                trace = execute_words(mem,r,0x2ace90,(0x2aceb8,0x2acc70))
                native(prev,current,candidate,flag,r[2],trace[-1]==0x2acc70)
    for args in ((0,0,0,1),(0,current,1,1),(0,current,0,2),(0x2000000,current,0,0)):
        native(*args,-1)
    print("PASS 2 paired exits, 16 EE traversal decisions and 4 atomic rejections on Windows/ARM64")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, epilog=(
        "Use decimal tick and hex registers. Check second PC=002ACEB8 and unchanged "
        "SP, RA and s0. Enter previous=s0, candidate=v0 at CE8C or s1 at CE90, "
        "current=exit v1 and result=exit v0. Verify exit s1=candidate."))
    parser.add_argument("folder", type=Path)
    parser.add_argument("tick", type=int)
    for name in ("pc", "sp", "ra", "previous", "candidate", "current", "result"):
        parser.add_argument(name, type=lambda s: int(s, 16))
    replay(**vars(parser.parse_args()))
