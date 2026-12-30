"""Local, bounded PCSX2 input and EE observation fixture for the supplied USA disc."""
import argparse
import csv
import ctypes
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import time

import pcsx2_probe as p

user = ctypes.windll.user32
user.SetProcessDPIAware()
keys = {"start": "J", "cross": "K", "up": "W", "down": "S", "left": "A",
        "right": "D", "circle": "L", "triangle": "I", "shot": "P", "r1": "R",
        "forward": "T", "back": "G", "move_left": "U", "move_right": "O",
        "camera_right": "Y", "camera_left": "H"}


def windows(process):
    found = {}
    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def visit(handle, _):
        hwnd = w.HWND(handle)
        pid = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value == process.pid and user.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(256)
            user.GetWindowTextW(hwnd, title, len(title))
            found[title.value] = handle
        return True
    user.EnumWindows(visit, 0)
    return found


def press(process, name, sock):
    hwnd = windows(process).get("Red Dead Revolver")
    if not hwnd or process.poll() is not None:
        raise RuntimeError("Private game window missing")
    vk = ord(keys[name])
    bits = 1 | (user.MapVirtualKeyW(vk, 0) << 16)
    for msg, flags in ((0x100, bits), (0x101, bits | 0xC0000000)):
        if not user.PostMessageW(w.HWND(hwnd), msg, vk, w.LPARAM(flags)):
            raise RuntimeError("Could not send game input")
        if msg == 0x100:
            time.sleep(0.08)
            held, = p.read(sock, [(0, 0x73B8C7) if name == "forward" else (2, 0x73B8FC)])
            time.sleep(0.45 if name == "forward" else 0.02)
    return held


def debugger_stop(process, out, number):
    """Capture only the private Qt debugger client. Resume the ELF entry stop once."""
    from PIL import ImageGrab
    time.sleep(0.45)
    hwnd = windows(process).get("PCSX2 Debugger")
    if not hwnd or process.poll() is not None:
        raise RuntimeError("Private debugger window missing")
    handle = w.HWND(hwnd)
    user.SetWindowPos(handle, None, 0, 0, 1660, 1420, 0x16)  # keep position, z-order, focus
    time.sleep(0.35)
    image = ImageGrab.grab(window=hwnd)
    image.save(out / f"debug-{number}.png")
    if number:
        # The low registers and ra usually occupy separate pages at 125% DPI.
        point = w.POINT(410, 390)
        user.ClientToScreen(handle, ctypes.byref(point))
        where = (point.x & 0xffff) | ((point.y & 0xffff) << 16)
        user.PostMessageW(handle, 0x200, 0, 410 | (390 << 16))
        for _ in range(10):
            user.PostMessageW(handle, 0x20A, w.WPARAM((-120 & 0xffff) << 16), w.LPARAM(where))
        time.sleep(0.35)
        ImageGrab.grab(window=hwnd).save(out / f"registers-{number}.png")
        # A newly stopped Qt register pane can retain stale rows until repainted.
        for _ in range(10):
            user.PostMessageW(handle, 0x20A, w.WPARAM(120 << 16), w.LPARAM(where))
        time.sleep(0.35)
        ImageGrab.grab(window=hwnd).save(out / f"arguments-{number}.png")
        return
    # Default 2.8.2 EE debugger layout on this Windows machine only.
    # Check the white Run triangle on the toolbar before sending the click.
    if (image.width < 1000 or image.height < 500 or
            max(image.getpixel((110, 60))[:3]) < 160 or
            min(image.getpixel((115, 61))[:3]) > 120):
        raise RuntimeError("Unrecognized debugger toolbar; check debug-0.png")
    point = 130 | (61 << 16)
    for msg, buttons in [(0x200, 0), (0x201, 1), (0x202, 0)]:
        if not user.PostMessageW(handle, msg, buttons, point):
            raise RuntimeError("Debugger Run command failed")
    time.sleep(0.35)


def records(sock, manager, tick):
    """Follow regular group heads as in 002B2F48, excluding groups 0 and 1."""
    if not p.pointer(manager, 0xe4):
        return None
    fields = [(2, 0x4f7e0c), (2, 0x4f80ac), (2, manager+0x84),
              (1, manager+0x24), (2, manager+0x34), (1, manager+0xdc), (2, manager+0xe0)]
    header = p.read(sock, fields)
    clock, current, table, capacity, base, groups, heads = header
    if (clock != tick or current != manager or table != 0x5071c8 or
            not 0 < capacity <= 512 or not 2 < groups <= 4096 or
            not p.pointer(base, capacity*704) or not p.pointer(heads, groups*10)):
        return None
    result = dict(manager=f"{manager:08X}", capacity=capacity, groups=groups,
                  base=f"{base:08X}", heads=f"{heads:08X}", examples=[])
    indices = []
    for start in range(2, groups, 128):
        ids = p.read(sock, [(1, heads+10*g) for g in range(start, min(start+128, groups))])
        indices.extend((start+i, n) for i, n in enumerate(ids) if n != 0xffff)
    if any(n >= capacity for _, n in indices):
        return None
    result["nonempty"] = len(indices)
    chain = []
    seen = set()
    for group, n in indices:
        source = heads + 10*group
        while n != 0xffff:
            if n >= capacity or n in seen:
                return None
            seen.add(n)
            r = base+704*n
            chain.append((group, n, source))
            source = r
            n, = p.read(sock, [(1, source)])
    for group, n, source in chain:
        r = base+704*n
        links = [(1, source), (1, r+16), (2, r+20)]
        idx, cell, h = p.read(sock, links)
        if idx != n or cell != group or not p.pointer(h, 0x90):
            return None
        links.extend([(2, h), (2, h+12), (2, h+0x8c)])
        before = p.read(sock, links)
        obj, body, ht = before[3:]
        if before[:3] != (idx, cell, h) or not p.pointer(obj, 4) or not p.pointer(ht, 16):
            return None
        ot, method = p.read(sock, [(2, obj), (2, ht+12)])
        if not p.pointer(ot, 0x3c) or (body and not p.pointer(body, 0x1b0)):
            return None
        target, = p.read(sock, [(2, ot+0x38)])
        bt = 0
        body_fields = {}
        if body:
            bt, = p.read(sock, [(2, body+0x1ac)])
            if not p.pointer(bt, 0x2c):
                return None
            slots = (0x0c, 0x10, 0x20, 0x24, 0x28)
            methods = p.read(sock, [(2, bt+off) for off in slots])
            if p.read(sock, [(2, body+0x1ac)]) != (bt,):
                return None
            body_fields["body_slots"] = {f"{off:02X}": f"{addr:08X}"
                                         for off, addr in zip(slots, methods)}
        if p.read(sock, links) != before:
            return None
        result["examples"].append(dict(group=group, index=n, record=f"{r:08X}",
            holder=f"{h:08X}", embedded=h == r+32, holder_table=f"{ht:08X}",
            slot0c=f"{method:08X}", object=f"{obj:08X}", object_table=f"{ot:08X}",
            slot38=f"{target:08X}", body=f"{body:08X}", body_table=f"{bt:08X}", **body_fields))
    result["linked"] = len(chain)
    return result if p.read(sock, fields) == header else None


def entry_candidate(sock, matrix, key, obj, holder, budget):
    """Test the owner+60 pose hypothesis. A matching tuple cannot prove a call."""
    owner = matrix-0x60
    if not p.pointer(owner, 0xc6) or not budget:
        return None, budget
    header = [(2, owner+0xb0), (2, owner+0xc0), (1, owner+0xc4)]
    parent, entries, count = p.read(sock, header)
    if parent or not 0 < count <= min(32, budget) or not p.pointer(entries, 0x50*count):
        return None, budget
    budget -= count
    fields = [(2, entries+i*0x50+j) for i in range(count) for j in (0, 4, 8, 12)]
    values = p.read(sock, fields)
    matches = [i for i in range(count) if values[4*i:4*i+4] == (key, obj, holder, 0)]
    if len(matches) != 1:
        return None, budget
    i, = matches
    if p.read(sock, header+fields[4*i:4*i+4]) != (parent, entries, count, key, obj, holder, 0):
        return None, budget
    return dict(owner=f"{owner:08X}", entries=f"{entries:08X}", count=count, index=i,
                address=f"{entries+i*0x50:08X}", key=key, object=f"{obj:08X}",
                holder=f"{holder:08X}"), budget


def pool_state(sock, state, tick):
    """Optional follow-up to a successful regular walk. None means a gap."""
    m, heads = (int(state[k], 16) for k in ("manager", "heads"))
    fields = [(2, 0x4f7e0c), (2, 0x4f80ac), (2, m+0x84), (2, m+0x34),
              (1, m+0x24), (2, m+0xe0), (1, m+2), (1, m+4), (2, m+8), (2, m+12),
              (1, heads), (1, heads+10)]
    header = p.read(sock, fields)
    if header[:6] != (tick, m, 0x5071c8, int(state["base"], 16), state["capacity"], heads):
        return None
    used, count, tags, indices, free, group1 = header[6:]
    if (not 0 <= used <= count <= 65535 or not count or
            not p.pointer(tags, count) or not p.pointer(indices, 2*count)):
        return None
    seen = {e["index"] for e in state["examples"]}
    for head in (free, group1):
        if head != 0xffff:
            if head >= state["capacity"] or head in seen:
                return None
            seen.add(head)
    keys, bindings, budget = {}, {}, 128
    for entry in state["examples"]:
        r, h, obj = (int(entry[k], 16) for k in ("record", "holder", "object"))
        if not p.pointer(obj, 0x4b):
            return None
        links = [(2, r+20), (1, r+16), (2, h), (2, h+12), (1, h+4), (1, obj+8),
                 (2, h+16), (2, obj+0x44), (0, obj+0x48), (0, obj+0x4a),
                 (2, h+0x8c), (2, obj)]
        before = p.read(sock, links)
        key = before[4]
        if (before[:4] != (h, entry["group"], obj, int(entry["body"], 16)) or
                key >= count or key != before[5] or key in keys or
                before[10:] != (int(entry["holder_table"], 16), int(entry["object_table"], 16))):
            return None
        mapping = [(0, tags+key), (1, indices+2*key)]
        tag, index = p.read(sock, mapping)
        matrix, stamp, flag48, flag4a = before[6:10]
        binding = dict(matrix=f"{matrix:08X}", stamp44=stamp, flag48=flag48, flag4a=flag4a)
        if (not entry["embedded"] and not before[3] and before[10:] == (0x507508, 0x507150)
                and matrix != obj+16):
            candidate, budget = entry_candidate(sock, matrix, key, obj, h, budget)
            if candidate:
                binding["candidate"] = candidate
        if (tag != 1 or index != entry["index"] or
                p.read(sock, links+mapping) != before+(tag, index)):
            return None
        keys[key] = index
        bindings[str(index)] = binding
    if len(keys) > used or p.read(sock, fields) != header:
        return None
    return dict(used=used, capacity=count, free_head=free, group1_head=group1,
                regular_keys={str(k): v for k, v in keys.items()}, bindings=bindings)


def start_path(words, root, local):
    """Collect a bounded prediction for comparison with the EE leaf register."""
    import math
    def unpack(value):
        return struct.unpack("<f", struct.pack("<I", value))[0]
    def single(value):
        return ctypes.c_float(value).value
    point = [unpack(x) for x in local[1:4]]
    path = []
    seen = set()
    node = root
    for _ in range(32):
        if not p.pointer(node, 32) or node in seen:
            return None
        seen.add(node)
        data = words(node, 8)
        bounds = [unpack(x) for x in data[:6]]
        if not all(map(math.isfinite, point+bounds)):
            return None
        if any(not bounds[i] <= point[i] <= bounds[i+3] for i in range(3)):
            return None
        path.append([node, *data])
        if not data[6]:
            return path
        if not p.pointer(data[6], 256):
            return None
        index = 0
        for i in range(3):
            mid = single(single(bounds[i]+bounds[i+3])*0.5)
            delta = single(mid-point[i])
            if not math.isfinite(delta):
                return None
            index |= (math.copysign(1, delta) < 0) << i
        node = data[6]+32*index
    return None


def query_frame(sock, target, sp=0x1f7f670):
    """Fixed Chapter 1 stack hypotheses. Check actual PC/SP in the refreshed panes."""
    def words(addr, count):
        if not 1 <= count <= 128 or not p.pointer(addr, count*4):
            raise ValueError("Invalid query block")
        return p.read(sock, [(2, addr+i*4) for i in range(count)])

    def leaf_table(node):
        if not p.pointer(node, 0x20):
            return None
        table, = words(node + 0x1c, 1)
        if not p.pointer(table, 0x1a):
            return None
        count, = p.read(sock, [(1, table + 0x18)])
        size = max(0x20, 0x1a + 2 * count)
        if count > 0x10000 or not p.pointer(table, size):
            return None
        sample_count = min(count, 128)
        return dict(table=table, table_words=words(table, 8),
                    indices=p.read(sock, [(1, table + 0x1a + 2 * i)
                                           for i in range(sample_count)]),
                    sample_count=sample_count)

    q = words(sp, 64)
    if q[40] != {0x1f7f670: 0x1f7f820, 0x1f7f600: 0x1f7f790}[sp]:
        return None
    if not p.pointer(q[62]-8, 8) or q[62] > 0x54a000:
        return None
    edge = words(q[62]-8, 1)[0]
    if edge & 0xfc1fffff != 0xf809 and edge != 0x0c0afc5a:
        return None
    frame = dict(requested_pc=target, query_sp=sp, query_ra=q[62], caller_pc_word=edge,
                 world=q[:7], local=q[8:15],
                 result=q[16:27], output_ptr=q[40], caller_result=words(q[40], 11),
                 counters=words(0x4f7ec8, 7))
    if target in (0x2bf524, 0x2aca90):
        return frame
    saved = words(sp-0x120+0xc0, 20)
    if saved[18] != 0x2bf52c or saved[8] != sp+0x40:
        return None
    record = saved[0]
    if not p.pointer(record, 0x40):
        return None
    link = words(record+4, 1)[0]
    if not p.pointer(link, 16):
        return None
    obj = words(link+12, 1)[0]
    if not p.pointer(obj, 0x90):
        return None
    fields = words(obj, 36)
    if not p.pointer(fields[0], 0x5c) or words(fields[0]+0x58, 1)[0] != 0x2aca90:
        return None
    root = fields[0x7c//4]
    if not p.pointer(root, 32):
        return None
    frame.update(record=record, candidate=obj, table=fields[0], root=root,
                 root_words=words(root, 8), count=fields[20], trace=words(sp-0x120, 35))
    frame["start_path"] = start_path(words, root, frame["local"])
    if frame["start_path"]:
        leaf = leaf_table(frame["start_path"][-1][0])
        if leaf:
            frame["start_leaf_table"] = leaf["table"]
            frame["start_leaf_table_words"] = leaf["table_words"]
            frame["start_leaf_indices"] = leaf["indices"]
            frame["start_leaf_index_sample_count"] = leaf["sample_count"]
    if target in (0x2acdcc, 0x2acddc, 0x2bf52c, 0x2bf538):
        face = words(sp-0x200+0x60, 28)
        if (face[26] == 0x2acdcc and face[14] == sp+0x40 and face[16] == obj
                and face[8] < min(fields[20], 65536) and p.pointer(face[10], 32)):
            address = fields[27]+face[8]*32
            if p.pointer(fields[27], 32) and p.pointer(address, 32):
                frame.update(last_index=face[8], last_leaf=face[10],
                             leaf_words=words(face[10], 8), face_words=words(address, 8),
                             helper_scratch=face[:3])
                leaf = leaf_table(face[10])
                if leaf:
                    frame["leaf_table"] = leaf["table"]
                    frame["leaf_table_words"] = leaf["table_words"]
                    frame["leaf_indices"] = leaf["indices"]
                    frame["leaf_index_sample_count"] = leaf["sample_count"]
    return frame


def run(process, sock, out, args, expected):
    start = time.monotonic()
    events = list(args.events)
    ready = False
    last_nodes = None
    last_manager = None
    last_records = None
    next_check = 0
    stops = 0
    checks = [(2, a) for a in p.SIGNATURES]
    with (out / "scene.csv").open("w", newline="") as log, \
            (out / "tree.jsonl").open("w") as tree, \
            (out / "records.jsonl").open("w") as details:
        writer = csv.writer(log)
        writer.writerow(["ms", *p.FIELDS, "pad", "event", "held"])
        while time.monotonic() - start < args.seconds and process.poll() is None:
            time.sleep(0.04)
            status, = struct.unpack("<I", p.request(sock, b"\x0f"))
            if status == 1 and args.break_at:
                debugger_stop(process, out, stops)
                if stops:
                    if args.verify_clear:
                        print("Check registers-1.png for the startup clear at 00100138")
                        return
                    if not ready:
                        raise RuntimeError("Stopped before verified stage 2")
                    paused = dict(zip(p.FIELDS, p.read(sock, list(p.FIELDS.values()))))
                    print("Paused", paused)
                    frozen = {"values": paused, "tree": p.snapshot(sock, paused, budget=512),
                              "records": records(sock, paused["manager"], paused["counter"])}
                    if frozen["tree"] is None:
                        frozen["root_only"] = p.snapshot(sock, paused, include_entry=False)
                    if args.break_at in (0x2b1d88, 0x2ace8c):
                        stacks = {}
                        for helper_sp in (0x1f7f550, 0x1f7f5b0, 0x1f7f620):
                            query_sp = helper_sp + 0x50
                            addresses = [(2, helper_sp + 4 * i) for i in range(32)]
                            addresses += [(2, query_sp + off)
                                          for off in (0x20, 0x24, 0x28, 0x84, 0x88)]
                            stacks[f"{query_sp:08X}"] = {
                                "helper_sp": helper_sp,
                                "words": p.read(sock, addresses)
                            }
                        frozen["traversal_stacks"] = stacks
                    if args.break_at in (0x2bf524, 0x2aca90, 0x2acb70, 0x2acb80, 0x2acbb4,
                                         0x2acdcc, 0x2acddc, 0x2bf52c, 0x2bf538) and not args.watch_exit:
                        frames = [query_frame(sock, args.break_at, sp)
                                  for sp in (0x1f7f670, 0x1f7f600)]
                        frozen["query_frames"] = [q for q in frames if q]
                        if not frozen["query_frames"]:
                            print("Ignored non-query stop", flush=True)
                            debugger_stop(process, out, 0)
                            stops = 0
                            continue
                    if struct.unpack("<I", p.request(sock, b"\x0f")) != (1,):
                        raise RuntimeError("Debugger resumed during read")
                    (out / "paused.json").write_text(json.dumps(frozen, indent=2))
                    return
                stops += 1
                continue
            if status != 0:
                continue
            data = p.read(sock, checks + list(p.FIELDS.values()) + [(2, 0x73B8FC)])
            if data[:len(expected)] != expected:
                if ready:
                    raise ValueError("EE signature changed")
                continue
            if not ready:
                serial = p.request(sock, b"\x0c")[4:-1].decode()
                crc = p.request(sock, b"\x0d")[4:-1].decode().upper()
                if (serial, crc) != (p.SERIAL, "E169BAF8"):
                    raise ValueError("Disc mismatch")
                ready = True
                print(serial, crc, windows(process), flush=True)
            row = dict(zip(p.FIELDS, data[len(expected):-1]))
            tick = row["counter"]
            if row["context"] != 0x505430 or tick != row["counter_end"]:
                continue
            event = ""
            if events and events[0][0] <= tick:
                _, event = events.pop(0)
            ms = round((time.monotonic()-start)*1000)
            if row["manager"] != last_manager or event:
                print(tick, "manager", hex(row["manager"]), "count", row["registered"], event, flush=True)
                last_manager = row["manager"]
            held = press(process, event, sock) if event else ""
            writer.writerow([ms, *row.values(), data[-1], event, held])
            if row["manager"] and not event and tick >= next_check:
                details_now = records(sock, row["manager"], tick)
                next_check = tick + (20 if details_now else 2)
                if details_now is not None and details_now != last_records:
                    print(json.dumps(dict(counter=tick, **details_now)), file=details, flush=True)
                    last_records = details_now
            nodes = p.snapshot(sock, row, include_entry=False)
            if nodes is not None and nodes != last_nodes:
                print(json.dumps(dict(counter=tick, nodes=nodes)), file=tree, flush=True)
                last_nodes = nodes
    if not ready or last_nodes is None:
        raise RuntimeError("No matching EE samples")
    print("Final counter", tick, "pending events", len(events))
    if args.break_at:
        print("No secondary debugger stop captured in this interval")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=24, choices=range(5, 301), metavar="5..300")
    parser.add_argument("--fast", action="store_true")
    parser.add_argument("--break-at", type=lambda s: int(s, 16))
    parser.add_argument("--after", type=int, default=0, help="Minimum clock counter for EE breakpoint")
    parser.add_argument("--watch-exit", action="store_true",
                        help="Also enable the three exit write watchpoints, excluding startup zero fill")
    parser.add_argument("--verify-clear", action="store_true",
                        help="Watch the exit selector without filtering out the startup clear")
    parser.add_argument("--chapter", action="store_true", help="Navigate to Chapter 1 without a card")
    parser.add_argument("events", nargs="*", help="counter:button, e.g. 600:start 720:cross")
    args = parser.parse_args()
    if args.verify_clear:
        if args.chapter or args.events or args.watch_exit or args.break_at or args.after:
            parser.error("--verify-clear requires a dedicated run")
        args.break_at = 0x79e010
    if args.watch_exit and not args.break_at:
        parser.error("Use --watch-exit with a control breakpoint")
    if args.after and (not args.break_at or not 0 < args.after < 100000):
        parser.error("--after requires a breakpoint and counter in 1..99999")
    args.events = [(int(t), k) for t, k in (s.split(":") for s in args.events)]
    if args.chapter:
        args.events = [(560, "start"), (900, "start"), (1110, "cross"), (1430, "cross"),
                       (1730, "start"), (2000, "cross"), (2250, "cross"), (2500, "cross"),
                       (2780, "cross"), (3120, "cross")] + args.events
    if (len(args.events) > 80 or any(t < 0 or k not in keys for t, k in args.events)
            or args.events != sorted(args.events)):
        parser.error("Use up to 80 ordered input events")
    image = (p.OUT / "stage2.bin").read_bytes()
    if hashlib.sha256(image).hexdigest() != p.IMAGE_HASH or not p.ISO.is_file():
        raise ValueError("Local image or ISO missing or incorrect")
    expected = tuple(struct.unpack_from("<I", image, a-0x100000)[0] for a in p.SIGNATURES)
    out = Path(tempfile.mkdtemp(prefix="scene-", dir=p.OUT))
    print(out, flush=True)
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
        bios = p.profile(out, Path.home() / "Documents/PCSX2/inis/PCSX2.ini", port)
    with (out / "PCSX2/inis/PCSX2.ini").open("a") as f:
        f.write("[InputSources]\nKeyboard = true\nSDL = false\nXInput = false\n"
                "[Hotkeys]\nScreenshot = Keyboard/P\n[Pad1]\nType = DualShock2\n")
        for name, letter in keys.items():
            if name != "shot":
                binding = {"forward": "LUp", "back": "LDown",
                           "move_left": "LLeft", "move_right": "LRight",
                           "camera_right": "RRight", "camera_left": "RLeft"}.get(
                               name, name.capitalize())
                f.write(f"{binding} = Keyboard/{letter}\n")
    flags = ["-unlimited"] if args.fast else []
    if args.break_at:
        p.debugger_settings(out)
        path = out / "PCSX2/inis/debuggersettings/SLUS-20500_E169BAF8.json"
        settings = json.loads(path.read_text())
        kind = "2" if args.verify_clear else "8"
        selected = [bp for bp in settings["Breakpoints"]
                    if bp["TYPE"] == kind and int(bp["OFFSET"], 16) == args.break_at]
        if len(selected) != 1:
            parser.error("Choose an existing EE code breakpoint")
        selected[0]["X"] = "2" if args.verify_clear else "1"
        if args.after:
            selected[0]["CONDITION"] = f"[0x004F7E0C] >= 0x{args.after:X}"
        if args.watch_exit:
            for bp in settings["Breakpoints"]:
                if bp["TYPE"] == "2":
                    bp["CONDITION"] = "pc != 0x00100138"
                    selected.append(bp)
        settings["Breakpoints"] = selected
        path.write_text(json.dumps(settings))
        flags.append("-debugger")
    try:
        shutil.copyfile(bios, out / "PCSX2/bios" / bios.name)
        process = subprocess.Popen([p.EXE, "-datapath", out, "-batch", "-nofullscreen",
                                    *flags, "-fastboot", "--", p.ISO], cwd=p.EXE.parent)
        try:
            with p.connect(process, port, time.monotonic()+15) as sock:
                run(process, sock, out, args, expected)
        finally:
            p.close(process)
    finally:
        shutil.rmtree(out / "PCSX2/bios")


if __name__ == "__main__":
    main()
