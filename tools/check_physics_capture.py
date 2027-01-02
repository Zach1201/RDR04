"""Verify local capture_physics debugger stops, independent of asynchronous walks.

The last LOOP closes the previous interval. It never asserts that the next
interval is empty. Positive calls require separate review of receiver, caller,
activation source and service arguments before native schedule replay.
"""
import argparse
from collections import Counter
import configparser
import json
import math
from pathlib import Path
import struct
import sys

if __package__:
    from . import capture_physics as capture, check_physics_trace as trace, physics_panes
else:
    import capture_physics as capture
    import check_physics_trace as trace
    import physics_panes


def verify_plan(folder):
    profile = folder/"PCSX2"
    capture.check_profile(profile/"inis/PCSX2.ini")
    log = (profile/"logs/emulog.txt").read_text(encoding="utf-8")
    required = ("PCSX2 v2.8.2", "Serial: SLUS-20500", "CRC: E169BAF8",
                "UpdateVSyncRate: Mode Changed to NTSC.", "XInput controller 0 connected.",
                "McdSlot 0 [File]: [disabled/empty filename]",
                "McdSlot 1 [File]: [disabled/empty filename]")
    if not all(token in log for token in required) or "Loading state" in log:
        raise ValueError("Unverified VM, disc, pad, state or cards")
    plan = json.loads((folder/"plan.json").read_text())
    settings = profile/"inis/debuggersettings/SLUS-20500_E169BAF8.json"
    staged = json.loads(settings.read_text())["Breakpoints"]
    if not 1 <= len(staged) <= 64 or staged != plan["breakpoints"]:
        raise ValueError("Breakpoint plan changed")
    points = {}
    for bp in staged:
        pc = int(bp["OFFSET"], 16)
        if bp["X"] != "1" or bp["TYPE"] != "8" or pc in points:
            raise ValueError("Disabled, duplicate or non-code breakpoint")
        points[pc] = bp["CONDITION"]
    watch = plan.get("watch", False)
    if watch:
        if not plan["play"] or plan.get("motion") or plan.get("first"):
            raise ValueError("Invalid filtered capture mode")
        expected = capture.breakpoints({}, plan["start"], plan["intervals"], play=True, watch=True)
        if points != {int(bp["OFFSET"], 16): bp["CONDITION"] for bp in expected}:
            raise ValueError("Unexpected watch filters")
    for pc in (capture.HOLDER, capture.EXIT, *capture.BODY, *capture.RETURNS):
        if watch and (pc in capture.WATCH_FILTERS or pc == 0x468CFC):
            continue
        if points.get(pc) != "":
            raise ValueError(f"Missing unconditional breakpoint at {pc:08X}")
    if capture.LOOP not in points:
        raise ValueError("Missing outer breakpoint")
    if plan.get("motion"):
        for pc, ra in capture.DERIVED_SERVICES.items():
            if points.get(pc) != f"ra==0x{ra:X}" or points.get(ra) != "":
                raise ValueError("Incomplete derived service breakpoints")
    return points


def selected_stops(path, bounds=None):
    first, last = bounds if bounds is not None else (1, capture.MAX_STOPS)
    if not 1 <= first <= last <= capture.MAX_STOPS:
        raise ValueError("Invalid stop range")
    if path.stat().st_size > 64*1024*1024:
        raise ValueError("Oversized stop log")
    count = 0
    with path.open(encoding="utf-8") as stream:
        for i, line in enumerate(stream, 1):
            if i > capture.MAX_STOPS:
                raise ValueError("Too many stops")
            row = json.loads(line)
            if trace.u32(row["stop"], "ordinal") != i:
                raise ValueError(f"Stop log gap at {i}")
            if first <= i <= last:
                if "error" in row or row["context"] != 0x505430:
                    raise ValueError(f"Invalid stop {i}")
                count += 1
                yield row
    if not count or (bounds is not None and count != last-first+1):
        raise ValueError("Incomplete stop range")


def read_stops(folder, points, bounds=None):
    known = physics_panes.alphabet()
    rows = []
    for row in selected_stops(folder/"stops.jsonl", bounds):
        i = row["stop"]
        stepped = row.get("returned_from") == capture.HOLDER
        reg = physics_panes.registers(folder, i, known, stepped=stepped)
        pc = reg["pc"]
        cell = capture.timing_pc(folder/f"registers-{i}.png", stepped=stepped)
        if (cell is not None or pc in (capture.LOOP, capture.BLANK, capture.SUBMIT)) and cell != pc:
            raise ValueError(f"Instruction and register PCs disagree at stop {i}")
        logged = row.get("gpr", reg)
        # Never replace a recorded number. Check recovered digits against
        # frozen memory; s5 is also independently visible on both GPR panes.
        if "v0" in logged and logged["v0"] is None:
            if ((pc == capture.SUBMIT and reg["v0"] == row["submission_count"]) or
                    (pc == 0x3EDDD4 and row.get("returned_from") == capture.DERIVED and
                     reg["v0"] == row["body_words"][0x1A8//4])):
                logged = dict(logged, v0=reg["v0"])
        if (pc == 0x2BB6A4 and "s3" in logged and logged["s3"] is None
                and reg["s3"] == (row["binding_holder"][1] & 0xFFFF)):
            logged = dict(logged, s3=reg["s3"])
        if (pc in capture.MOTION_CHAIN and "s5" in logged and logged["s5"] is None
                and reg["s5"] == (row["cp0_count"]-45) & 0xFFFFFFFF):
            logged = dict(logged, s5=reg["s5"])
        if row.get("pc", pc) != pc or logged != reg:
            raise ValueError(f"Register mismatch at stop {i}")
        if pc not in points and not stepped:
            raise ValueError(f"Unexpected stop PC {pc:08X}")
        for key in ("tick", "raw_bits", "dt_bits", "cp0_count", "vblank_count",
                    "submission_count", "manager", "registered"):
            trace.u32(row[key], key)
        if pc in capture.BODY:
            row["f12"] = trace.float_bits(physics_panes.f12(folder, i, known), "f12")
        rows.append(dict(row, pc=pc, gpr=reg))
    return rows


def check_binding(row):
    """002BB6A4: after 002B6A40, before the call that inserts this record."""
    reg = row["gpr"]
    record = trace.address(reg["s5"], "record")
    if row["pc"] != 0x2BB6A4 or reg["ra"] != row["pc"] or record > 0x2000000-0x2C0:
        raise ValueError("Invalid binding return or record span")
    head, holder = row["binding_record"], row["binding_holder"]
    if len(head) != 8 or len(holder) != 36:
        raise ValueError("Incomplete binding snapshot")
    for word in (*head, *holder):
        trace.u32(word, "binding word")
    body = trace.words(row["binding_body"], "binding body")
    key = trace.u32(reg["s3"], "key")
    obj = trace.address(holder[0], "object")
    if (head[5] != record+0x20 or reg["s2"] != record+0xC0 or holder[3] != reg["s2"] or
            reg["s4"] != record+0x270 or holder[0x6C//4] != reg["s4"] or
            key >= 0xFFFF or holder[1] & 0xFFFF != key or holder[-1] != 0x507508 or
            body[-1] != trace.BODY_TABLE or holder[4] not in (obj+0x10, reg["s2"]+0x60)):
        raise ValueError("Inconsistent embedded binding")
    if holder[4] == reg["s2"]+0x60 and (holder[8:20] != body[24:36] or holder[20:26] != body[16:22]):
        raise ValueError("Binding pose or velocity mismatch")
    state = row.get("records")
    membership = ""
    if state is not None and state.get("pool") is not None:
        base = trace.address(int(state["base"], 16), "pool base")
        index, remainder = divmod(record-base, 0x2C0)
        capacity = trace.u32(state["capacity"], "record capacity")
        pool = state["pool"]
        if (state["manager"] != f"{row['manager']:08X}" or remainder or
                not 0 <= index < capacity <= 512 or base+capacity*0x2C0 > 0x2000000 or
                key >= pool["capacity"] or any(i["index"] == index for i in state["examples"])):
            raise ValueError("Invalid binding pool or already linked record")
        for name in ("free_head", "group1_head"):
            n = trace.u32(pool[name], name)
            if n != 0xFFFF and (n >= capacity or n == index):
                raise ValueError("Invalid pool head at binding")
        membership = (f" index={index} free={pool['free_head']} group1={pool['group1_head']}"
                      f" regular={state['linked']}")
    return (f"Binding record={record:08X} holder={head[5]:08X} body={reg['s2']:08X} "
            f"object={obj:08X} key={key} ready={(holder[34] >> 16) & 255} "
            f"counter={body[0x1A8//4]}{membership}")


def binding_observation(before, after):
    """Report only direct matches at the next frozen stop in the same pool."""
    if (before["pc"] != 0x2BB6A4 or after["stop"] != before["stop"]+1 or
            before["manager"] != after["manager"]):
        return None
    old, new = before.get("records"), after.get("records")
    if (not old or not new or not old.get("pool") or not new.get("pool") or
            any(old[k] != new[k] for k in ("manager", "base", "capacity"))):
        return None
    record = before["gpr"]["s5"]
    index = (record-int(old["base"], 16))//0x2C0
    key = before["gpr"]["s3"]
    if new["pool"]["group1_head"] == index:
        return f"slot {index} observed as group 1 head"
    if new["pool"]["regular_keys"].get(str(key)) != index:
        return None
    matches = [e for e in new["examples"] if e["index"] == index]
    if len(matches) != 1:
        raise ValueError("Inconsistent regular key walk")
    item = matches[0]
    if (item["record"] != f"{record:08X}" or item["holder"] != f"{record+32:08X}" or
            item["body"] != f"{record+0xC0:08X}" or
            item["object"] != f"{before['binding_holder'][0]:08X}"):
        return None  # The same key and slot can be reused with a new holder.
    if (item["holder_table"] != "00507508" or item["slot0c"] != "002B7030" or
            item["body_table"] != "0050C868" or not 2 <= item["group"] < new["groups"]):
        raise ValueError("Unexpected regular binding tables or group")
    same = trace.words(item["body_words"], "regular body") == before["binding_body"]
    return f"slot {index} key {key} observed in group {item['group']} equal_body={same}"


def owner_replacement(rows):
    """0046EB2C..0046EBA4: bracket release, registration and the key store."""
    if tuple(r["pc"] for r in rows) != capture.OWNER:
        raise ValueError("Incomplete owner replacement stops")
    before, released, register, returned, stored = rows
    regs = before["gpr"]
    for k in ("sp", "s0", "s1", "s2"):
        trace.address(regs[k], "owner "+k)
    manager = trace.address(before["manager"], "owner manager")
    for i, row in enumerate(rows):
        if (row["stop"] != before["stop"]+i or
                any(row[k] != before[k] for k in ("manager", "tick", "cp0_count")) or
                any(row["gpr"][k] != regs[k] for k in ("sp", "s0", "s1", "s2"))):
            raise ValueError("Owner capture gap, clock change or frame mismatch")
        for field, size in (("owner_entry", 20), ("owner_object", 19), ("owner_holder", 36)):
            if field == "owner_holder" and i < 2:
                continue
            if len(row[field]) != size:
                raise ValueError("Incomplete "+field)
            for word in row[field]:
                trace.u32(word, field)
    key, obj = before["owner_entry"][:2]
    trace.address(obj, "owner object")
    holder = trace.address(register["owner_entry"][2], "external holder")
    if (key >= 0xFFFF or before["owner_object"][2] & 0xFFFF != key or
            any(r["owner_entry"][:2] != [key, obj] for r in rows[:4]) or
            any(r["owner_entry"][2] != holder for r in rows[2:]) or
            any(r["owner_object"][0] != before["owner_object"][0] for r in rows)):
        raise ValueError("Owner object or entry changed")
    for call, result, target, delay in ((before, released, 0x2B3268, 0x8E250000),
                                        (register, returned, 0x2B3110, 0x8E250008)):
        if (call["owner_link"] != [0x0040F809, delay] or
                call["gpr"]["a0"] != manager or call["owner_table"] != 0x5071C8 or
                call["gpr"]["v0"] != target or call["owner_method"] != target or
                result["gpr"]["ra"] != call["pc"]+8):
            raise ValueError("Unexpected owner call or return")
    if (any(r["owner_object"][2] & 0xFFFF != 0xFFFF for r in (released, register)) or
            register["owner_holder"][1] & 0xFFFF != 0xFFFF or
            any(r["owner_object"][17] != (before["tick"]+1) & 0xFFFFFFFF or
                r["owner_object"][18] & 0xFF00FF != 1 for r in rows[1:])):
        raise ValueError("Missing release marker, stamp or invalidated key")
    for row in rows[2:]:
        h = row["owner_holder"]
        if h[0] != obj or h[3] or h[4] != regs["s0"] or h[-1] != 0x507508:
            raise ValueError("Unexpected external holder links")
    new_key = trace.u32(returned["gpr"]["v0"], "registration key")
    if (new_key >= 0xFFFF or stored["gpr"]["ra"] != returned["pc"] or
            stored["owner_entry"][:3] != [new_key, obj, holder] or
            any(r[k][index] & 0xFFFF != new_key for r in rows[3:]
                for k, index in (("owner_object", 2), ("owner_holder", 1)))):
        raise ValueError("Registration result disagrees with stored keys")
    def binding(row, value):
        state = row["records"]
        if state["manager"] != f"{manager:08X}":
            raise ValueError("Wrong pool manager")
        index = state["pool"]["regular_keys"].get(str(value))
        matches = [e for e in state["examples"] if e["index"] == index]
        if len(matches) != 1 or matches[0]["object"] != f"{obj:08X}":
            raise ValueError("Missing owner object in regular walk")
        return matches[0]
    old, new = binding(before, key), binding(stored, new_key)
    if binding(returned, new_key) != new:
        raise ValueError("Registration changed before the key store")
    if (new["holder"] != f"{holder:08X}" or new["body"] != "00000000" or new["embedded"] or
            new["slot0c"] != "002B7030" or new["holder_table"] != "00507508"):
        raise ValueError("Registration absent from regular walk")
    # Verify the intermediate free-list state even when both endpoint
    # walks have the same object, record, key and group.
    initial = before["records"]
    pool = initial["pool"]
    slot = trace.u32(old["index"], "released slot")
    capacity = trace.u32(initial["capacity"], "record capacity")
    base = trace.address(int(initial["base"], 16), "record base")
    record = base+slot*0x2C0
    used = trace.u32(pool["used"], "used keys")
    if (not slot < capacity <= 512 or base+capacity*0x2C0 > 0x2000000 or
            not 0 < used <= pool["capacity"] <= 65535 or pool["free_head"] == slot or
            old["record"] != f"{record:08X}" or not old["embedded"] or
            old["holder"] != f"{record+32:08X}" or old["body"] != f"{record+0xC0:08X}" or
            trace.words(old["body_words"], "released body")[-1] != trace.BODY_TABLE or
            new["record"] != old["record"] or new["index"] != slot):
        raise ValueError("Expected an embedded body and immediate record reuse")
    for i, row in enumerate(rows):
        state = row["records"]
        current = state["pool"]
        free = i in (1, 2)
        if (any(state[k] != initial[k] for k in ("manager", "base", "capacity")) or
                current["capacity"] != pool["capacity"] or
                current["used"] != used-int(free) or
                current["free_head"] != (slot if free else pool["free_head"]) or
                (free and (str(key) in current["regular_keys"] or
                           any(e["index"] == slot for e in state["examples"])))):
            raise ValueError("Inconsistent release or registration pool state")
    return (f"Owner stops {before['stop']}..{stored['stop']} entry={regs['s1']:08X} "
            f"owner={regs['s2']:08X} object={obj:08X} key={key}->{new_key} "
            f"slot={old['index']}->{new['index']} holder={old['holder']}->{new['holder']} "
            f"body={old['body']}->{new['body']} group={old['group']}->{new['group']} "
            f"used={used}->{used-1}->{used} stamp={stored['owner_object'][17]}")


def array_force(before, step):
    """Compare the 003EEBF0 addition between the array producer and step."""
    reg = before["gpr"]
    item = trace.address(before["array_item"], "motion item")
    obj = trace.address(reg["s3"], "motion object")
    entries, count = before["array_header"]
    count = trace.u32(count, "motion count") & 0xFFFF
    index = trace.u32(reg["s2"], "motion index")
    if (item > 0x2000000-0x284 or obj > 0x2000000-0x398 or
            not index < count <= 256 or trace.address(entries, "items")+4*count > 0x2000000 or
            not (trace.u32(before["enabled"], "item enabled") & 255) or
            reg["s0"] != 4*index or reg["a0"] != item+0x40 or
            reg["a1"] != trace.address(reg["sp"], "stack")+16 or
            before["force_xy"] != [0, 0xC11CCCCD]):
        raise ValueError("Invalid array item or force argument")
    if (before["pc"] != 0x468D6C or step["pc"] != capture.STEP or
            step["stop"] != before["stop"]+1 or step["body"] != item+0x40 or
            step["gpr"]["a0"] != step["body"] or step["gpr"]["ra"] != 0x468D8C or
            step["link_words"] != [0x0C0FB742, 0x24840040] or
            step["f12"] != before["dt_bits"] or
            any(step["gpr"][k] != reg[k] for k in ("sp", "s0", "s2", "s3")) or
            any(step[k] != before[k] for k in ("tick", "manager", "cp0_count", "dt_bits"))):
        raise ValueError("Array force and step receiver mismatch")
    expected = trace.words(before["motion_body"], "array producer")
    # 00468D70 clears the last component in the jal delay slot.
    for i, word in enumerate((*before["force_xy"], 0), 0x90//4):
        lhs, rhs = struct.unpack("<ff", struct.pack("<II", trace.float_bits(expected[i], "force"), word))
        try:
            expected[i], = struct.unpack("<I", struct.pack("<f", lhs+rhs))
        except OverflowError as exc:
            raise ValueError("Array force overflow") from exc
        trace.float_bits(expected[i], "force sum")
    if trace.words(step["body_words"], "array step") != expected:
        raise ValueError("Array producer result differs at step entry")
    return (f"Array stops {before['stop']}..{step['stop']} object={obj:08X} index={index} "
            f"body={step['body']:08X} force_y={before['motion_body'][37]:08X}->{expected[37]:08X}")


def check_pairs(rows):
    """Keep holder and independent body calls separate; require actual return stops."""
    pending = []
    pairs = []
    epilogue = None
    joined = set()
    for row in rows:
        pc, reg = row["pc"], row["gpr"]
        if pc in (capture.HOLDER, *capture.BODY, *capture.DERIVED_SERVICES):
            if len(pending) >= 8 or not reg["sp"] or not reg["ra"] or epilogue is not None:
                raise ValueError("Invalid call stack")
            trace.address(reg["a0"], "receiver")
            trace.address(reg["sp"], "stack")
            trace.address(reg["ra"], "return")
            trace.address(reg["ra"]-8, "link")
            if len(row["link_words"]) != 2:
                raise ValueError("Missing delay slot")
            trace.u32(row["link_words"][1], "delay slot")
            link = trace.u32(row["link_words"][0], "link instruction")
            if link != (0x0C000000 | (pc >> 2)) and (
                    (link & 0xFC1FFFFF) != 0xF809 or (link >> 21) & 31 == 0):
                raise ValueError("Unrecognized link; review possible tail transfer")
            if pc == capture.HOLDER:
                if (row["holder"] != reg["a0"] or len(row["holder_words"]) != 36 or
                        row["holder_words"][3] != row.get("body", 0) or
                        row["holder_words"][-1] not in (0x507508, 0x507198)):
                    raise ValueError("Holder binding mismatch")
            elif row.get("body") != reg["a0"]:
                raise ValueError("Body receiver mismatch")
            if pc in capture.DERIVED_SERVICES:
                if (not pending or pending[-1]["pc"] != capture.DERIVED or
                        pending[-1]["body"] != row["body"] or
                        reg["sp"] != pending[-1]["gpr"]["sp"]-0xE0 or
                        reg["ra"] != capture.DERIVED_SERVICES[pc] or
                        row["link_words"] != [0x0C000000 | (pc >> 2), 0x0200202D]):
                    raise ValueError("Invalid derived service call")
            if reg["ra"] in (*capture.JOINS, 0x3EE360):
                parent = capture.JOINS.get(reg["ra"], capture.PARTIAL)
                children = (capture.STEP,) if parent == capture.HOLDER else (
                    capture.INTEGRATE, capture.DERIVED)
                if (not pending or pending[-1]["pc"] != parent or pc not in children or
                        pending[-1].get("body") != row.get("body") or
                        pending[-1]["stop"] in joined):
                    raise ValueError("Mismatched nested service")
            pending.append(row)
        elif pc in capture.JOINS and "returned_from" not in row:
            # BEQ 002B7220 and BC1F 003EDD30 can reach the same PC as a
            # child return. Require the parent frame and its skip predicate.
            if not pending or pending[-1]["pc"] != capture.JOINS[pc]:
                raise ValueError("Unexpected branch join")
            parent = pending[-1]
            if (parent["stop"] in joined or row["tick"] != parent["tick"] or
                    reg["sp"] != parent["gpr"]["sp"] - (32 if pc == 0x2B723C else 48)):
                raise ValueError("Invalid branch join frame")
            if pc == 0x2B723C:
                if (reg["a0"] != 0 or reg["s0"] != parent["holder"] or
                        row["holder"] != parent["holder"] or row["holder_words"][3] != 0):
                    raise ValueError("Missing null body at holder join")
            elif (reg["a0"] != parent["body"] or row["body"] != parent["body"] or
                  trace.words(row["body_words"], "skip") != trace.words(parent["body_words"], "step")):
                raise ValueError("Changed body on skipped integration")
            joined.add(parent["stop"])
        elif pc == capture.EXIT:
            if (not pending or pending[-1]["pc"] != capture.HOLDER or epilogue is not None or
                    reg["ra"] != pending[-1]["gpr"]["ra"]):
                raise ValueError("Unpaired holder epilogue")
            epilogue = row["stop"]
        elif "returned_from" in row or pc in capture.RETURNS or pc in capture.DERIVED_SERVICES.values():
            if not pending:
                raise ValueError("Unexpected return")
            entry = pending.pop()
            if (entry["pc"] != row.get("returned_from") or entry["gpr"]["ra"] != pc or
                    entry["gpr"]["sp"] != reg["sp"] or entry["tick"] != row["tick"] or
                    entry.get("body") != row.get("body") or entry.get("holder") != row.get("holder")):
                raise ValueError("Mismatched call/return")
            if entry["pc"] == capture.HOLDER:
                if epilogue != row["stop"]-1:
                    raise ValueError("Missing jr ra observation")
                if (len(row["holder_words"]) != 36 or row["holder_words"][3] != row.get("body", 0) or
                        row["holder_words"][-1] != entry["holder_words"][-1]):
                    raise ValueError("Changed holder binding")
                epilogue = None
            if entry["pc"] in (capture.HOLDER, capture.STEP, capture.PARTIAL) and entry["stop"] not in joined:
                raise ValueError("Missing child return or branch join")
            if pc in (*capture.JOINS, 0x3EE360) and pending:
                joined.add(pending[-1]["stop"])
            for key in ("v0", "v1"):
                trace.u32(reg[key], f"return {key}")
            if entry.get("body"):
                before = trace.words(entry["body_words"], "entry")
                after = trace.words(row["body_words"], "return")
                if before[-1] != after[-1]:
                    raise ValueError("Body table changed")
                if "derived_words" in entry or "derived_words" in row:
                    for snapshot in (entry, row):
                        if before[-1] != 0x513D10 or len(snapshot["derived_words"]) != 8:
                            raise ValueError("Invalid derived body extension")
                        for word in snapshot["derived_words"]:
                            trace.u32(word, "derived word")
            pairs.append((entry, row))
        elif pc == capture.LOOP and pending:
            raise ValueError("Open call at frame boundary")
    if pending:
        raise ValueError("Missing return stop")
    return pairs


def intervals(rows, points):
    """Check only adjacent outer calls. Other clock readers can run during startup."""
    indices = [i for i, row in enumerate(rows) if row["pc"] == capture.LOOP]
    for first, last in zip(indices, indices[1:]):
        a, b = rows[first], rows[last]
        if b["tick"] != a["tick"] + 1:
            raise ValueError("Nonconsecutive outer clock; split timing windows before replay")
        elapsed = ((b["cp0_count"]-a["cp0_count"]) & 0xFFFFFFFF)/294912000
        raw, = struct.unpack("<f", struct.pack("<I", b["raw_bits"]))
        if not 0 < elapsed < 1 or not math.isclose(elapsed, raw, abs_tol=0.000001):
            raise ValueError("Guest Count disagrees with raw clock delta")
        events = rows[first+1:last]
        for pc, key in ((capture.BLANK, "vblank_count"), (capture.SUBMIT, "submission_count")):
            if pc in points:
                observations = [row[key] for row in events if row["pc"] == pc]
                if (len(observations) != ((b[key]-a[key]) & 0xFFFFFFFF) or
                        any(v != ((a[key]+i) & 0xFFFFFFFF) for i, v in enumerate(observations, 1))):
                    raise ValueError(f"Incomplete {key} events")
        yield a, b, events, elapsed


def control_trace(windows):
    """Export only measured holder-negative controls, never a gameplay schedule."""
    if not windows:
        raise ValueError("No complete outer interval")
    frames = []
    for a, b, events, _ in windows:
        if any(row["pc"] not in (capture.BLANK, capture.SUBMIT) for row in events):
            raise ValueError("Non-timing event requires manual review; no empty export")
        frames.append(dict(frame=a["tick"], boundary_pc=capture.LOOP, calls=[],
                           **{key: a[key] for key in ("tick", "dt_bits", "cp0_count",
                                                      "vblank_count", "submission_count")}))
    control = dict(schema="rdr-physics-trace-v1", purpose="timing-control", frames=frames,
                   closing_boundary={k: b[k] for k in ("pc", "tick", "dt_bits", "cp0_count",
                                                        "vblank_count", "submission_count")},
                   environment=dict(serial="SLUS-20500", crc="E169BAF8", profile="private",
                                    muted=True, memory_cards=False, save_state_loaded=False,
                                    game_data_transferred=False))
    trace.validate(control)
    return control


def walk_summary(path):
    """Audit changed regular-list snapshots separately from debugger events."""
    if path.stat().st_size > 64*1024*1024:
        raise ValueError("Oversized walk log")
    previous, previous_pool, tick = {}, None, -1
    counts = Counter()
    changes = Counter()
    with path.open(encoding="utf-8") as stream:
        for i, line in enumerate(stream, 1):
            if i > 100000:
                raise ValueError("Too many walks")
            row = json.loads(line)
            state = row["records"]
            if trace.u32(row["tick"], "walk tick") <= tick:
                raise ValueError("Non-increasing walk tick")
            tick = row["tick"]
            manager = trace.address(int(state["manager"], 16), "manager")
            base = trace.address(int(state["base"], 16), "record base")
            capacity = trace.u32(state["capacity"], "capacity")
            groups = trace.u32(state["groups"], "groups")
            entries = state["examples"]
            if (not 0 < capacity <= 512 or base+capacity*0x2C0 > 0x2000000 or
                    not 2 < groups <= 4096 or not isinstance(entries, list) or
                    len(entries) != state["linked"] or len(entries) > capacity):
                raise ValueError("Invalid walk layout")
            pool = manager, base, capacity, groups, state["heads"]
            bodies, seen = {}, set()
            for entry in entries:
                index = trace.u32(entry["index"], "record index")
                group = trace.u32(entry["group"], "record group")
                record = base+index*0x2C0
                holder = trace.address(int(entry["holder"], 16), "holder")
                obj = trace.address(int(entry["object"], 16), "object")
                if (index >= capacity or index in seen or not 2 <= group < groups or
                        entry["record"] != f"{record:08X}" or
                        entry["embedded"] is not (holder == record+32) or
                        entry["holder_table"] not in ("00507508", "00507198") or
                        entry["slot0c"] != "002B7030"):
                    raise ValueError("Inconsistent walk record or holder")
                seen.add(index)
                if entry["body"] == "00000000" and entry["body_table"] == "00000000":
                    continue
                if (not entry["embedded"] or entry["body"] != f"{record+0xC0:08X}" or
                        entry["body_table"] != "0050C868" or entry["holder_table"] != "00507508" or
                        entry["body_slots"] != {"0C": "003ED490", "10": "003ED4B8",
                                                "20": "003EDD08", "24": "003EDE40", "28": "003EEA88"}):
                    raise ValueError("Unsupported walk body binding")
                bodies[index, obj, holder, entry["body"]] = group
            counts[manager, len(bodies)] += 1
            if pool == previous_pool:
                changes[manager] += sum(previous[k] != bodies[k] for k in previous.keys() & bodies.keys())
            previous, previous_pool = bodies, pool
    if not counts:
        raise ValueError("Missing walk observations")
    return counts, changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--export-control", action="store_true")
    parser.add_argument("--walks", action="store_true", help="also audit the entire separate walk log")
    parser.add_argument("--stops", nargs=2, type=int, metavar=("FIRST", "LAST"),
                        help="check only this inclusive, contiguous range of original ordinals")
    args = parser.parse_args()
    try:
        points = verify_plan(args.folder)
        if points[capture.STEP]:
            print("Filtered watch: embedded 00468CF4 steps excluded; no full body cadence or control export")
            if args.export_control:
                raise ValueError("Filtered capture cannot establish an empty timing control")
        rows = read_stops(args.folder, points, args.stops)
        if args.stops:
            print(f"Selected stops {args.stops[0]}..{args.stops[1]} only")
        for row in rows:
            print(f"{row['stop']:02} {row['pc']:08X} tick={row['tick']} "
                  f"manager={row['manager']:08X} fields={row['vblank_count']} "
                  f"submissions={row['submission_count']}")
            if row["pc"] == 0x2BB6A4:
                print(check_binding(row))
            if row["pc"] == 0x468CF4:
                body = trace.words(row["motion_body"], "embedded marker")
                force = [trace.float_bits(w, "force/torque") for w in body[36:42]]
                if (row["gpr"]["s1"] != trace.address(row["gpr"]["s3"], "object")+0x130 or
                        not any(w & 0x7FFFFFFF for w in force)):
                    raise ValueError("Unexpected embedded force marker")
                print("Unpaired embedded force/torque:", " ".join(f"{w:08X}" for w in force))
        for a, b in zip(rows, rows[1:]):
            observation = binding_observation(a, b)
            if observation:
                print(f"{a['stop']}..{b['stop']}: {observation}")
            if a["pc"] == 0x468D6C and "array_item" in a:
                print(array_force(a, b))
        if rows[-1]["pc"] == 0x468D6C:
            raise ValueError("Missing step after array producer")
        if all(pc in points for pc in capture.OWNER):
            remaining = 0
            for i, row in enumerate(rows):
                if i < remaining or row["pc"] not in capture.OWNER:
                    continue
                remaining = i+len(capture.OWNER)
                print(owner_replacement(rows[i:remaining]))
        pairs = check_pairs(rows)
        for entry, result in pairs:
            print(f"Pair {entry['stop']}..{result['stop']} PC={entry['pc']:08X} "
                  f"RA={entry['gpr']['ra']:08X} A0={entry['gpr']['a0']:08X}")
        windows = list(intervals(rows, points))
        for a, b, events, elapsed in windows:
            print(f"{a['tick']} -> {b['tick']}: {elapsed*1000:.5f} ms "
                  f"VBlanks={(b['vblank_count']-a['vblank_count']) & 0xFFFFFFFF} "
                  f"submissions={(b['submission_count']-a['submission_count']) & 0xFFFFFFFF} "
                  f"holder stops={sum(r['pc'] == capture.HOLDER for r in events)}")
        print(f"Verified {len(rows)} stops; {len(windows)} complete intervals; {len(pairs)} pairs")
        if args.walks:
            counts, changes = walk_summary(args.folder/"walks.jsonl")
            print("Changed snapshots only; address matches cannot establish continuity or execution.")
            for (manager, bodies), count in counts.items():
                print(f"{manager:08X}: {count} snapshots with {bodies} regular bodies")
            for manager, count in changes.items():
                print(f"{manager:08X}: {count} group differences at matching addresses")
        if args.export_control:
            if pairs:
                raise ValueError("Positive call evidence requires manual review")
            data = control_trace(windows)
            with (args.folder/"control.json").open("x", encoding="utf-8") as f:
                json.dump(data, f, indent=2)
    except (ValueError, KeyError, TypeError, IndexError, OSError, configparser.Error) as exc:
        print(f"INCOMPLETE: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
