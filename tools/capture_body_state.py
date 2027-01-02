"""Private PCSX2 2.8.2 USA disc: pair three record-pool body constructors.

Requires the local analysis/pcsx2_probe.py and pcsx2_scene.py helpers,
Pillow, and the reviewed Windows debugger layout. No PINE writes or shared
memory cards. Only the new VM's debugger and game windows receive input.
"""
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
MANAGER, POOL = 0xDCD0B0, 0xDCFBE0
RECORDS = [POOL + 704*i for i in range(3)]
PCS = (0x3ED3DC, 0x3ED454)  # before first body store; after ra restore, before s0 restore

# Reviewed low words of s0, s2, s3, ra, pc and highlighted disassembly PC.
# Reject stale panes and different layouts instead of guessing the stop order.
PANES = (
    "65cb78c2381607028be8f24b30538228940f8fad7e7607fbba89b6eaf2dd376f",
    "f98db2f367dde451279244523934559dda024ccfdc01452b4d5306dd3f9c014d",
    "de894a49f3b4c6559138da380034d6a46c3fda99c5e5c9d91bfa9d7e1369735e",
    "d3b807c077a58f05e2e4c569730a5677e146e7035ba165f60f9e1b105d55a391",
    "ed9e5cc284dd10f39fee29ff5e084c27a537df07d9a0180f3cfadab335afc15f",
    "19ba02a2e4b4a649ba3470f08a9f9ac49f6aa2efe160e68084061ca6b1d3c757",
)


def verify_pool_identities(rows):
    if len(rows) != len(PANES):
        raise ValueError("expected six pool constructor stops")
    for i, row in enumerate(rows):
        index, phase = divmod(i, 2)
        r = RECORDS[index]
        if (row.get("body") != r+0xC0 or row.get("record") != r or
                row.get("manager") != MANAGER or row.get("call") != index+1 or
                row.get("counter") != rows[0].get("counter") or
                row.get("counter_end") != row.get("counter") or
                row.get("pc") != 0x3ED3B8 or row.get("stop_pc") != PCS[phase] or
                row.get("phase") != ("entry", "return")[phase]):
            raise ValueError(f"wrong body or call identity at stop {i+1}")


def verify_pool(folder, rows):
    verify_pool_identities(rows)
    from PIL import Image
    boxes = [(760,260,855,277), (760,296,855,329), (760,523,855,561), (1060,355,1140,373)]
    for i, digest in enumerate(PANES, 1):
        with Image.open(folder/f"registers-{i}.png") as pane:
            rgb = pane.convert("RGB")
            data = b"".join(rgb.crop(box).tobytes() for box in boxes)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"unrecognized debugger registers at stop {i}")


def breakpoints(template):
    rows = []
    for pc in PCS:
        # 002B8A24..60: s2=manager, s6=pool, s3=record, a0=record+C0.
        # The pool pointer is not yet published in manager+34.
        record = "||".join(f"(s3==0x{r:X})" for r in RECORDS)
        guard = (f"(s2==0x{MANAGER:X})&&(s6==0x{POOL:X})&&({record})"
                 "&&(s0==s3+0xC0)&&(ra==0x2B8A60)")
        rows.append(dict(template, X="1", TYPE="8", OFFSET=f"{pc:08X}",
                         DESCRIPTION="Pool body", CONDITION=guard))
    return rows


def record(p, scene, process, sock, out, image):
    events = [(560, "start"), (905, "start"), (1110, "cross"), (1430, "cross"),
              (1735, "start"), (2010, "cross"), (2250, "cross"), (2500, "cross"),
              (2780, "cross"), (3120, "cross")]
    sig = (*p.SIGNATURES, *PCS, 0x2B8A58, 0x2B8A5C)
    expected = tuple(struct.unpack_from("<I", image, addr-0x100000)[0] for addr in sig)
    checks = [(2, addr) for addr in sig]
    deadline = time.monotonic()+120
    ready = started = False
    rows = []
    while time.monotonic() < deadline and process.poll() is None:
        time.sleep(0.03)
        status, = struct.unpack("<I", p.request(sock, b"\x0f"))
        if status == 1 and not started:
            scene.debugger_stop(process, out, 0)
            started = True
            continue
        if status not in (0, 1):
            continue
        if p.read(sock, checks) != expected:
            if ready or status == 1:
                raise ValueError("unexpected game image")
            continue
        if not ready:
            identity = [p.request(sock, op)[4:-1].decode().upper() for op in (b"\x0c", b"\x0d")]
            if identity != [p.SERIAL, "E169BAF8"]:
                raise ValueError("unexpected disc")
            ready = True
        tick, context = p.read(sock, [(2, 0x4F7E0C), (2, 0x747E80)])
        if status == 0:
            if context == 0x505430 and events and events[0][0] <= tick:
                scene.press(process, events.pop(0)[1], sock)
            if tick > 4000:
                break
            continue
        i, phase = divmod(len(rows), 2)
        r = RECORDS[i]
        body = r + 0xC0
        fields = [(2, 0x4F7E0C), (2, POOL-16), (1, MANAGER+0x24), (2, r+0xAC)]
        fields += [(2, body+4*j) for j in range(108)] + [(2, 0x4F7E0C)]
        sample = p.read(sock, fields)
        scene.debugger_stop(process, out, len(rows)+1)
        if (sample[:4] != (tick, 200, 200, 0x507508) or sample[-1] != tick or
                p.read(sock, fields) != sample or p.request(sock, b"\x0f") != b"\1\0\0\0"):
            raise ValueError("unstable pause or unexpected pool")
        if phase and (sample[-2] != 0x50C868 or rows[-1]["counter"] != tick):
            raise ValueError("unexpected constructor return")
        rows.append(dict(call=i+1, phase=("entry", "return")[phase], pc=0x3ED3B8,
                         stop_pc=PCS[phase], body=body, manager=MANAGER, record=r,
                         counter=tick, counter_end=sample[-1], words=sample[4:-1]))
        print(f"stop {len(rows)} tick {tick} body {body:08X}", flush=True)
        if len(rows) == 2*len(RECORDS):
            return rows
        scene.debugger_stop(process, out, 0)
    raise RuntimeError(f"incomplete constructor capture: {len(rows)} stops")


def main():
    sys.path.insert(0, str(ROOT / "analysis"))
    import pcsx2_probe as p
    import pcsx2_scene as scene

    image = (p.OUT / "stage2.bin").read_bytes()
    if hashlib.sha256(image).hexdigest() != p.IMAGE_HASH or not p.ISO.is_file():
        raise ValueError("check local image and disc")
    out = Path(tempfile.mkdtemp(prefix="body-", dir=p.OUT))
    print(out, flush=True)
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
        bios = p.profile(out, Path.home()/"Documents/PCSX2/inis/PCSX2.ini", port)
    with (out/"PCSX2/inis/PCSX2.ini").open("a") as f:
        f.write("[InputSources]\nKeyboard = true\nSDL = false\nXInput = false\n"
                "[Pad1]\nType = DualShock2\nStart = Keyboard/J\nCross = Keyboard/K\n")
    p.debugger_settings(out)
    path = out/"PCSX2/inis/debuggersettings/SLUS-20500_E169BAF8.json"
    settings = json.loads(path.read_text())
    settings["Breakpoints"] = breakpoints(settings["Breakpoints"][0])
    path.write_text(json.dumps(settings))
    try:
        shutil.copyfile(bios, out/"PCSX2/bios"/bios.name)
        process = subprocess.Popen([p.EXE, "-datapath", out, "-batch", "-nofullscreen",
                                    "-unlimited", "-debugger", "-fastboot", "--", p.ISO],
                                   cwd=p.EXE.parent)
        try:
            with p.connect(process, port, time.monotonic()+15) as sock:
                rows = record(p, scene, process, sock, out, image)
        finally:
            p.close(process)
    finally:
        shutil.rmtree(out/"PCSX2/bios")
    verify_pool(out, rows)
    (out/"body_state.jsonl").write_text("".join(json.dumps(row)+"\n" for row in rows))
    print("Verified six debugger panes. Replay with tools/check_body_state.py --verify-pool", out)


if __name__ == "__main__":
    main()
