"""Private PCSX2 2.8.2 EE debugger capture. Controller only; read-only PINE.

Run without arguments for a short unattended startup control. --play keeps
the normal controller mapping and watches for physics during manual play.
All output stays in the local, ignored analysis directory.
"""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
LOOP, BLANK, SUBMIT = 0x1005C8, 0x3B931C, 0x3BB278
HOLDER, EXIT = 0x2B7030, 0x2B7054
STEP, PARTIAL, INTEGRATE, DERIVED = 0x3EDD08, 0x3EE270, 0x3EDE40, 0x49BB30
BODY = (STEP, PARTIAL, INTEGRATE, DERIVED)
MOTION_CHAIN = (0x468B84, STEP, DERIVED, 0x3EDDD4, 0x468CFC)
DERIVED_SERVICES = {0x3EFD88: 0x49C2C0, 0x3F0048: 0x49C2D4, 0x3F0120: 0x49C598}
OWNER = (0x46EB2C, 0x46EB34, 0x46EB78, 0x46EB80, 0x46EBA4)
# Long controller run: omit only the recurring 00468CF4 wrapper and its
# child. The wrapper saves its own link at sp+18 before the virtual call.
# Keep holder, partial, array and other body routes visible.
WATCH_FILTERS = {
    STEP: "ra!=0x468CFC",
    DERIVED: "(ra!=0x3EDDD4)||([sp+0x18]!=0x468CFC)",
    INTEGRATE: "(ra!=0x3EDDD4)||([sp+0x18]!=0x468CFC)",
    0x3EDDD4: "[sp+0x18]!=0x468CFC",
}
RETURNS = (0x2B723C, 0x456E28, 0x468CFC, 0x468D8C, 0x45692C, 0x3EDDD4, 0x3EE360)
# These addresses are also branch destinations when the child is skipped.
JOINS = {0x2B723C: HOLDER, 0x3EDDD4: STEP}
TIMING = dict(tick=0x4F7E0C, cp0_count=0x7487B0, raw_bits=0x4F7E28, dt_bits=0x4F7DF0,
              vblank_count=0x762084, submission_count=0x79FE40, manager=0x4F80AC,
              registered=0x79F170, context=0x747E80, pad=0x73B8FC)
MAX_STOPS = 96


def controller_profile(p, out, source, port):
    config = configparser.ConfigParser(interpolation=None, strict=False)
    config.optionxform = str
    config.read(source, encoding="utf-8-sig")
    pad = config["Pad1"]
    if pad.get("Type") != "DualShock2":
        raise ValueError("Expected the existing DualShock2 mapping")
    # Copy only physical pad bindings, preserving case; never copy hotkeys.
    mapping = {k: v for k, v in pad.items() if v.startswith(("XInput-", "SDL-"))
               and "Keyboard/" not in v and "\n" not in v}
    if not {"Start", "Cross", "LUp", "LDown", "LLeft", "LRight"} <= mapping.keys():
        raise ValueError("Missing physical Pad1 controls")
    bios = p.profile(out, source, port)
    ini = out / "PCSX2/inis/PCSX2.ini"
    config.clear()
    config.read(ini, encoding="utf-8")
    config["InputSources"] = {"Keyboard": "false", "SDL": "true", "XInput": "true"}
    config["Pad1"] = {"Type": "DualShock2", **mapping}
    with ini.open("w", encoding="utf-8") as f:
        config.write(f)
    check_profile(ini)
    return bios


def check_profile(ini):
    settings = configparser.ConfigParser(interpolation=None, strict=False)
    settings.read(ini, encoding="utf-8-sig")
    for section, key, required in (
        ("MemoryCards", "Slot1_Enable", False), ("MemoryCards", "Slot2_Enable", False),
        ("SPU2/Output", "OutputMuted", True), ("EmuCore", "SaveStateOnShutdown", False),
        ("EmuCore", "EnableCheats", False), ("EmuCore", "EnablePatches", False),
        ("InputSources", "Keyboard", False), ("InputSources", "XInput", True),
    ):
        if settings.getboolean(section, key) != required:
            raise ValueError(f"Unexpected {section}/{key}")
    if any("Keyboard/" in value for value in settings["Pad1"].values()):
        raise ValueError("Unexpected keyboard binding")


def breakpoints(template, start, intervals, first=False, play=False, motion=False, watch=False):
    clock = "[0x004F7E0C]"
    window = f"({clock}>=0x{start:X})&&({clock}<=0x{start+intervals:X})"
    if play:
        # Both sticks clicked on the normal pad request an extra timing window.
        # Never change bindings or inject input. Physics stops are unconditional.
        window = f"({window})||(([0x0073B8FC]&0x600)==0x600)"
    if motion:
        # Optional trigger only. This address was seen in one run. Recheck
        # the actual receiver at every stop, even if the address is reused.
        # Skip the long transition after the first observed reset.
        window = (f"({window})||(([0x0149518C]==0x513D10)&&"
                  f"([0x01495188]>=2)&&([0x01495188]<=0x{intervals+2:X}))")
    points = {pc: window for pc in (LOOP, BLANK, SUBMIT, 0x4589F8)}
    if first:
        points = {LOOP: ""}
    for pc in (HOLDER, EXIT, 0x2BC1F0, 0x2BB6A4, 0x468B84, 0x468D6C, *BODY, *RETURNS):
        points[pc] = ""
    if motion:
        del points[0x2BB6A4]
        for pc, ra in DERIVED_SERVICES.items():
            points[pc] = f"ra==0x{ra:X}"
            points[ra] = ""
    elif play:
        # Loading can replace embedded bodies in less than a tick. Capture
        # the release and registration even if no timed body method runs.
        # 0046EB84 is a delay slot. Break on the actual return PC instead.
        for pc in OWNER:
            points[pc] = "([0x004F80AC]!=0xDCD0B0)&&([0x004F80AC]!=0x13E1550)"
        points[0x46EBA4] += "&&(ra==0x46EB80)"
    if watch:
        for pc in (0x2BB6A4, 0x468B84, 0x468CFC):
            del points[pc]
        points.update(WATCH_FILTERS)
        # Inspect actual force and torque immediately before the skipped
        # embedded call. A positive marker alone is never a paired step.
        components = "|".join(f"[s1+0x{off:X}]" for off in range(0x90, 0xA8, 4))
        points[0x468CF4] = f"(({components})&0x7FFFFFFF)!=0"
    return [dict(template, X="1", TYPE="8", OFFSET=f"{pc:08X}", DESCRIPTION=f"EE {pc:08X}",
                 CONDITION=condition) for pc, condition in points.items()]


def timing_pc(path, *, stepped=False):
    from PIL import Image
    if __package__:
        from .check_loop_cadence import PC_CELLS
        from .physics_panes import pc_box
    else:
        from check_loop_cadence import PC_CELLS
        from physics_panes import pc_box
    with Image.open(path) as im:
        cell = im.crop(pc_box(im, stepped=stepped)).convert("RGB")
        return PC_CELLS.get(hashlib.sha256(cell.tobytes()).hexdigest())


def snapshot_receiver(p, sock, row, active):
    """Keep non-grid bodies visible. Never deduce their identity from a grid walk."""
    reg = row["gpr"]
    pc = reg["pc"]
    def words(addr, count):
        if not addr or not p.pointer(addr, count*4) or not 1 <= count <= 128:
            raise ValueError("Invalid EE snapshot span")
        fields = [(2, addr+i*4) for i in range(count)]
        snapshot = p.read(sock, fields)
        if p.read(sock, fields) != snapshot:
            raise ValueError("Unstable EE snapshot")
        return snapshot

    if pc in (HOLDER, *BODY, *DERIVED_SERVICES):
        if not reg["ra"] or not reg["sp"] or not reg["a0"] or len(active) >= 8:
            raise ValueError("Missing link or excessive call depth")
        row["link_words"] = words(reg["ra"]-8, 2)
        active.append((pc, reg["ra"], reg["sp"], reg["a0"]))
    if pc == 0x2BB6A4:
        row["binding_record"] = words(reg["s5"], 8)
        row["binding_holder"] = words(row["binding_record"][5], 36)
        row["binding_body"] = words(reg["s2"], 108)
    if pc == 0x2BC1F0:
        row["dispatch_body"] = words(reg["a0"], 108)
    if pc == 0x468B84:
        if not reg["s3"] or not p.pointer(reg["s3"], 0x380):
            raise ValueError("Invalid motion receiver")
        row["motion_params"] = words(reg["s3"]+0x350, 12)
        row["motion_body"] = words(reg["s3"]+0x130, 108)
        if row["motion_body"][-1] == 0x513D10:
            row["derived_words"] = words(reg["s3"]+0x2E0, 8)
    if pc == 0x468D6C:
        if not reg["s3"] or reg["s2"] is None or not reg["sp"]:
            raise ValueError("Missing motion item registers")
        row["motion_body"] = words(reg["a0"], 108)
        row["array_header"] = words(reg["s3"]+0x120, 2)
        entries, count = row["array_header"]
        if not entries or not 0 <= reg["s2"] < (count & 0xFFFF) <= 256:
            raise ValueError("Invalid motion index")
        item, = words(entries+4*reg["s2"], 1)
        if item+0x40 != reg["a0"] or reg["a1"] != reg["sp"]+16:
            raise ValueError("Invalid motion item")
        row["array_item"] = item
        row["enabled"], = words(item+0x280, 1)
        # Z is set to zero in the pending jal delay slot.
        row["force_xy"] = words(reg["a1"], 2)
    if pc == 0x468CF4:
        if not reg["s3"] or reg["s1"] != reg["s3"]+0x130:
            raise ValueError("Unexpected embedded force receiver")
        row["motion_body"] = words(reg["s1"], 108)
        row["motion_params"] = words(reg["s3"]+0x350, 12)
    if pc in OWNER:
        row["owner_entry"] = words(reg["s1"], 20)
        row["owner_object"] = words(row["owner_entry"][1], 19)
        if pc in (0x46EB78, 0x46EB80, 0x46EBA4):
            row["owner_holder"] = words(row["owner_entry"][2], 36)
        if pc in (0x46EB2C, 0x46EB78):
            if not reg["a0"] or reg["a0"] != row["manager"]:
                raise ValueError("Unexpected owner manager")
            row["owner_link"] = words(pc, 2)
            row["owner_table"], = words(reg["a0"]+0x84, 1)
            if not row["owner_table"]:
                raise ValueError("Missing owner table")
            row["owner_method"], = words(row["owner_table"]+(0x34 if pc == 0x46EB2C else 0x20), 1)
    if not active:
        return
    entry, ra, sp, receiver = active[-1]
    if pc not in (entry, ra, EXIT) and JOINS.get(pc) != entry:
        return
    if pc == ra and reg["sp"] != sp:
        raise ValueError("Stack mismatch on return")
    if entry == HOLDER:
        row["holder"] = receiver
        row["holder_words"] = words(receiver, 36)
        body = row["holder_words"][3]
        if row["holder_words"][-1] not in (0x507508, 0x507198):
            raise ValueError("Unrecognized holder table")
    else:
        body = receiver
    if body:
        row["body"] = body
        row["body_words"] = words(body, 108)
        table = row["body_words"][-1]
        if table == 0x513D10:
            row["derived_words"] = words(body+0x1B0, 8)
        if not p.pointer(table, 0x54):
            raise ValueError("Invalid body table")
        row["body_slots"] = words(table+0x20, 3)
        row["slot50"], = words(table+0x50, 1)
        row["seed"], = words(0x770D30, 1)
    if pc == ra:
        row["returned_from"] = entry
        active.pop()


def save_float_pane(scene, process, out, number):
    """Keep the original FPR display for manual f12 review. Never infer it from dt_bits."""
    from PIL import Image, ImageGrab
    from pcsx2_cadence import click
    from physics_panes import pc_box
    hwnd = scene.windows(process)["PCSX2 Debugger"]
    with Image.open(out/f"arguments-{number}.png") as top:
        click(process, hwnd, 360, 142)
        try:
            time.sleep(.35)
            with ImageGrab.grab(window=hwnd) as fp:
                box = pc_box(top)
                pane = (8, 156, 850, 530)
                if (fp.size != top.size or fp.crop(box).tobytes() != top.crop(box).tobytes()
                        or fp.crop(pane).tobytes() == top.crop(pane).tobytes()):
                    raise ValueError("Unverified FPR tab change or stale stop")
                fp.save(out/f"fpr-{number}.png")
        finally:
            click(process, hwnd, 72, 142)
            time.sleep(.35)


def capture_stop(p, scene, process, sock, out, number, row, known, active, stepped=False):
    from physics_panes import registers
    scene.debugger_stop(process, out, number)
    timing = timing_pc(out/f"registers-{number}.png", stepped=stepped)
    row["gpr"] = registers(out, number, known, stepped=stepped)
    row["pc"] = row["gpr"]["pc"]
    if (timing is not None or row["pc"] in (LOOP, BLANK, SUBMIT)) and timing != row["pc"]:
        raise ValueError("Timing PC disagrees with disassembly")
    snapshot_receiver(p, sock, row, active)
    if row["pc"] in BODY:
        save_float_pane(scene, process, out, number)
    state = scene.records(sock, row["manager"], row["tick"])
    if state is not None:
        state["pool"] = scene.pool_state(sock, state, row["tick"])
        for item in state["examples"]:
            h, body = (int(item[key], 16) for key in ("holder", "body"))
            item["ready"], = p.read(sock, [(0, h+0x8A)])
            if body:
                item["body_words"] = p.read(sock, [(2, body+4*i) for i in range(108)])
    row["records"] = state


def record(p, scene, process, sock, out, image, points, args):
    from physics_panes import alphabet
    from pcsx2_cadence import click
    known = alphabet()
    active = []
    stepping_to = None
    pcs = [int(bp["OFFSET"], 16) for bp in points]
    addresses = tuple(dict.fromkeys((*p.SIGNATURES, *pcs)))
    signature = tuple(struct.unpack_from("<I", image, a-0x100000)[0] for a in addresses)
    batch = [(2, addr) for addr in (*addresses, *TIMING.values())]
    deadline = time.monotonic() + args.seconds
    started = ready = False
    stop = loops = 0
    last_manager = previous = None
    next_walk = 0
    with (out/"stops.jsonl").open("x", encoding="utf-8") as log, \
            (out/"walks.jsonl").open("x", encoding="utf-8") as walks:
        while time.monotonic() < deadline and process.poll() is None:
            time.sleep(.025)
            status, = struct.unpack("<I", p.request(sock, b"\x0f"))
            if status == 1 and not started:
                scene.debugger_stop(process, out, 0)
                started = True
                continue
            if status not in (0, 1):
                continue
            sample = p.read(sock, batch)
            if sample[:len(signature)] != signature:
                if ready or status == 1:
                    raise ValueError("Changed EE image")
                continue
            if not ready:
                identity = [p.request(sock, op)[4:-1].decode().upper() for op in (b"\x0c", b"\x0d")]
                if identity != [p.SERIAL, "E169BAF8"] or not started:
                    raise ValueError("Wrong disc or missing debugger entry")
                ready = True
                if args.play:
                    windows = scene.windows(process)
                    game = windows.get("Red Dead Revolver")
                    if game and scene.user.GetForegroundWindow() == windows.get("PCSX2 Debugger"):
                        # Raise only our game above our debugger without changing focus.
                        scene.user.SetWindowPos(scene.w.HWND(game), None, 0, 0, 0, 0, 0x13)
                print("Verified", *identity, "controller only", flush=True)
            row = dict(zip(TIMING, sample[len(signature):]))
            if row["manager"] != last_manager:
                last_manager = row["manager"]
                print(f"tick {row['tick']} manager {last_manager:08X}", flush=True)
            if status == 0:
                if args.play and last_manager and row["tick"] >= next_walk:
                    state = scene.records(sock, last_manager, row["tick"])
                    next_walk = row["tick"] + 3
                    if state is not None and state != previous:
                        print(json.dumps(dict(tick=row["tick"], records=state)), file=walks, flush=True)
                        previous = state
                if not args.play and not args.first and row["tick"] > args.start + args.intervals:
                    return stop
                continue
            stop += 1
            row["stop"] = stop
            try:
                capture_stop(p, scene, process, sock, out, stop, row, known, active,
                             stepped=stepping_to is not None)
                if stepping_to is not None and row["pc"] != stepping_to:
                    raise ValueError("Step did not reach the observed caller RA")
                if stepping_to is None and row["pc"] not in pcs:
                    raise ValueError("Unexpected debugger stop")
            except ValueError as exc:
                row["error"] = str(exc)
                print(json.dumps(row), file=log, flush=True)
                if (not args.play or stop >= MAX_STOPS or p.read(sock, batch) != sample or
                        p.request(sock, b"\x0f") != b"\1\0\0\0"):
                    raise
                # Preserve the gap. No pointer, return, or cadence claim can
                # carry over it; offline validation rejects the incomplete run.
                print(f"Unverified stop {stop}: {exc}; continuing play", flush=True)
                active.clear()
                stepping_to = None
                scene.debugger_stop(process, out, 0)
                continue
            if p.read(sock, batch) != sample or p.request(sock, b"\x0f") != b"\1\0\0\0":
                raise ValueError("Unstable debugger stop")
            print(json.dumps(row), file=log, flush=True)
            print(f"Stop {stop} PC {row['pc'] or 0:08X} tick {row['tick']} field {row['vblank_count']} "
                  f"submission {row['submission_count']}", flush=True)
            loops += row["pc"] == LOOP
            # Leave room to finish an observed nested call. Keep the hard cap.
            if (stop >= MAX_STOPS or (stop >= MAX_STOPS-16 and not active and
                                      row["pc"] not in (0x468B84, 0x468D6C)) or
                    ((args.first or args.motion) and loops == args.intervals + 1 and not active)):
                return stop
            stepping_to = None
            if row["pc"] == EXIT:
                if not active or active[-1][0] != HOLDER or row["gpr"]["ra"] != active[-1][1]:
                    raise ValueError("Unpaired holder epilogue")
                stepping_to = active[-1][1]
                # Step into jr ra; do not convert the epilogue itself to a return.
                click(process, scene.windows(process)["PCSX2 Debugger"], 220, 61)
                time.sleep(.35)
            else:
                scene.debugger_stop(process, out, 0)
    return stop


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--play", action="store_true")
    mode.add_argument("--first", action="store_true", help="stop on the very first outer calls")
    focus = parser.add_mutually_exclusive_group()
    focus.add_argument("--motion", action="store_true",
                        help="with --play, skip loading bindings and trace derived services and timing")
    focus.add_argument("--watch", action="store_true",
                       help="with --play, watch replacement, holder and array calls; filter embedded steps")
    parser.add_argument("--start", type=int, help="first clock value for the timing window")
    parser.add_argument("--intervals", type=int, default=3, choices=range(1, 11))
    parser.add_argument("--seconds", type=int)
    args = parser.parse_args()
    if (args.motion or args.watch) and not args.play:
        parser.error("--motion and --watch require --play")
    if args.start is None:
        args.start = 999900 if args.motion or args.watch else (3570 if args.play else 410)
    if args.seconds is None:
        args.seconds = 1800 if args.play else (240 if args.first else 100)
    if not 1 <= args.start < 1000000 or not 10 <= args.seconds <= 3600:
        parser.error("Expected start 1..999999, seconds 10..3600")
    sys.path.insert(0, str(ROOT/"analysis"))
    import pcsx2_probe as p
    import pcsx2_scene as scene

    image = (p.OUT/"stage2.bin").read_bytes()
    if hashlib.sha256(image).hexdigest() != p.IMAGE_HASH or not p.ISO.is_file():
        raise ValueError("Unexpected local image or missing disc")
    out = Path(tempfile.mkdtemp(prefix="physics-", dir=p.OUT))
    print(out, flush=True)
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
        bios = controller_profile(p, out, Path.home()/"Documents/PCSX2/inis/PCSX2.ini", port)
    p.debugger_settings(out)
    path = out/"PCSX2/inis/debuggersettings/SLUS-20500_E169BAF8.json"
    settings = json.loads(path.read_text())
    points = breakpoints(settings["Breakpoints"][0], args.start, args.intervals,
                         args.first, args.play, args.motion, args.watch)
    settings["Breakpoints"] = points
    path.write_text(json.dumps(settings))
    (out/"plan.json").write_text(json.dumps(dict(**vars(args), breakpoints=points), indent=2))
    try:
        shutil.copyfile(bios, out/"PCSX2/bios"/bios.name)
        launch = [p.EXE, "-datapath", out, "-batch", "-nofullscreen", "-debugger", "-fastboot"]
        if not args.play:
            launch.append("-unlimited")
        process = subprocess.Popen([*launch, "--", p.ISO], cwd=p.EXE.parent)
        try:
            with p.connect(process, port, time.monotonic()+15) as sock:
                stops = record(p, scene, process, sock, out, image, points, args)
        except ConnectionError as exc:
            # Closing the game can close PINE before process.poll() sees the exit.
            # Keep the frozen rows for offline review and fail the run closed.
            raise SystemExit(f"INCOMPLETE: PINE disconnected ({exc}); review {out}") from None
        finally:
            p.close(process)
    finally:
        shutil.rmtree(out/"PCSX2/bios")
    check_profile(out/"PCSX2/inis/PCSX2.ini")
    print(f"{stops} debugger stops; verify PCs before drawing conclusions:", out)
    if not stops:
        raise SystemExit(2)


if __name__ == "__main__":
    main()
