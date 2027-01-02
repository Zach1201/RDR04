"""Capture the first live stage-2 syscall-64 invocation in PCSX2.

Uses isolated PCSX2 2.8.2 profiles, the physical Pad1 mapping, exact EE
execution breakpoints, read-only PINE memory reads, and bounded screenshots.
No ISO, BIOS, save state, patch, card, or input data is copied into Git.
"""
import csv
import hashlib
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import time
from PIL import Image, ImageGrab

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "analysis"))
import pcsx2_probe as p
import pcsx2_scene as scene
from pcsx2_cadence import click
from capture_physics import controller_profile
from physics_panes import alphabet, cells, registers

ENTRY = 0x003CB224
THUNK_RETURN = 0x003CB228
RDRAM_END = 0x02000000
STACK_BEFORE = 0x40
STACK_AFTER = 0x120
POINTER_BYTES = 0x100
DEADLINE_SECONDS = 90
GPR_NAMES = ("zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
            "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
            "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
            "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra")


def u32hex(v):
    return f"{v & 0xFFFFFFFF:08X}"


def write_dump(folder, name, address, data):
    (folder / f"{name}.bin").write_bytes(data)
    lines = []
    for offset in range(0, len(data), 16):
        chunk = data[offset:offset + 16]
        words = " ".join(chunk[i:i+4][::-1].hex().upper()
                          for i in range(0, len(chunk), 4))
        lines.append(f"{address+offset:08X}: {words}")
    (folder / f"{name}.hex.txt").write_text("\n".join(lines) + "\n", encoding="ascii")


def read_bytes(sock, address, size):
    if size <= 0 or address < 0 or address + size > RDRAM_END:
        raise ValueError(f"EE memory range out of bounds: {address:08X}+{size:X}")
    # PINE supports bounded batches of aligned word reads. All targeted ranges
    # here are word-aligned and have word-multiple lengths.
    if address & 3 or size & 3:
        raise ValueError("Unaligned PINE word range")
    values = []
    for offset in range(0, size, 4 * 128):
        count = min(128, (size - offset) // 4)
        values.extend(p.read(sock, [(2, address + offset + 4*i) for i in range(count)]))
    return b"".join(struct.pack("<I", value) for value in values)


def read_words(sock, address, size):
    data = read_bytes(sock, address, size)
    return [struct.unpack_from("<I", data, off)[0] for off in range(0, size, 4)]


def find_callers(image):
    callers = set()
    base = 0x00100000
    for offset in range(0, len(image) - 3, 4):
        word, = struct.unpack_from("<I", image, offset)
        pc = base + offset
        destination = ((pc + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)
        if word >> 26 == 3 and destination == 0x003CB220:
            callers.add(pc)
    return callers


def dump_code(sock, folder, caller):
    ranges = ((0x003CB200, 0x54), (caller - 0x20, 0x44))
    code = {}
    for address, size in ranges:
        words = read_words(sock, address, size)
        code[u32hex(address)] = [u32hex(word) for word in words]
        lines = [f"{address + i*4:08X}: {word:08X}"
                 for i, word in enumerate(words)]
        label = "thunk" if address == 0x003CB200 else "caller"
        (folder / f"code-{label}.txt").write_text("\n".join(lines) + "\n", encoding="ascii")
    if read_words(sock, ENTRY, 4)[0] != 0x0000000C:
        raise ValueError("Expected syscall instruction is absent at the breakpoint address")
    return code


def physical_ee_address(value):
    if value < RDRAM_END:
        return value, "physical"
    if 0x80000000 <= value < 0x82000000:
        return value & 0x1FFFFFFF, "kseg0"
    if 0xA0000000 <= value < 0xA2000000:
        return value & 0x1FFFFFFF, "kseg1"
    return None, None


def snapshot_memory(sock, folder, sp, args, prefix):
    stack_start = sp - STACK_BEFORE
    stack_size = STACK_BEFORE + STACK_AFTER
    stack = read_bytes(sock, stack_start, stack_size)
    write_dump(folder, f"{prefix}-stack", stack_start, stack)
    ranges = {"stack": (stack_start, stack)}
    pointers = {}
    for index, value in enumerate(args):
        if value == 0:
            continue
        physical, segment = physical_ee_address(value)
        if value & 3:
            pointers[f"a{index}"] = {"guest_address": u32hex(value), "valid": False,
                                     "reason": "unaligned for 32-bit EE memory read"}
            continue
        if physical is None:
            pointers[f"a{index}"] = {"guest_address": u32hex(value), "valid": False,
                                     "reason": "outside mapped RDRAM and supported EE aliases"}
            continue
        size = min(POINTER_BYTES, RDRAM_END - physical) & ~3
        if not size:
            pointers[f"a{index}"] = {"guest_address": u32hex(value), "valid": False,
                                     "reason": "no bounded bytes remain in mapped EE RAM"}
            continue
        data = read_bytes(sock, physical, size)
        name = f"{prefix}-a{index}-guest-{value:08X}-phys-{physical:08X}"
        write_dump(folder, name, physical, data)
        pointers[f"a{index}"] = {
            "guest_address": u32hex(value), "physical_address": u32hex(physical),
            "segment": segment, "valid": True, "size": size,
            "alignment_mod_4": value % 4, "alignment_mod_8": value % 8,
            "alignment_mod_16": value % 16, "dump": f"{name}.bin",
        }
        ranges[f"a{index}"] = (physical, data)
    return ranges, pointers


def changed_ranges(before, after):
    out = []
    for name in sorted(set(before) & set(after)):
        address, left = before[name]
        other_address, right = after[name]
        if address != other_address or len(left) != len(right):
            raise ValueError(f"Memory range shape changed for {name}")
        i = 0
        while i < len(left):
            if left[i] == right[i]:
                i += 1
                continue
            start = i
            while i < len(left) and left[i] != right[i]:
                i += 1
            out.append({"range": name, "address": u32hex(address + start),
                        "length": i - start,
                        "before_hex": left[start:i].hex().upper(),
                        "after_hex": right[start:i].hex().upper()})
    return out


def parse_gpr_word(image, row, known):
    digits = "".join(known.get(mask, "?") for mask in cells(image, row))
    return None if "?" in digits else int(digits, 16)


def parse_full_gprs(folder, number, known):
    with Image.open(folder / f"arguments-{number}.png") as top, \
            Image.open(folder / f"registers-{number}.png") as low:
        values = {}
        for index in range(24):
            value = parse_gpr_word(top, index, known)
            if value is not None:
                values[index] = value
        for row in range(22):
            index = row + 10
            value = parse_gpr_word(low, row, known)
            if value is None:
                continue
            if index in values and values[index] != value:
                raise ValueError(f"GPR panes disagree for {GPR_NAMES[index]}")
            values[index] = value
    if set(values) != set(range(32)):
        raise ValueError(f"Incomplete GPR snapshot: {sorted(set(range(32))-set(values))}")
    return {GPR_NAMES[i]: u32hex(values[i]) for i in range(32)}


def parse_special_regs(folder, label, known):
    with Image.open(folder / f"{label}-register-tail.png") as image:
        values = {}
        for name, row in (("hi", 13), ("lo", 14)):
            digits = "".join(known.get(mask, "?") for mask in cells(image, row))
            if "?" in digits:
                raise ValueError(f"Could not transcribe {name.upper()} at {label}")
            values[name] = digits
    values["hi1"] = None
    values["lo1"] = None
    values["hi1_lo1_availability"] = "not exposed in the PCSX2 2.8.2 EE debugger register pane"
    return values


def parse_cp0(folder, label, known):
    fields = {"count": 9, "status": 12, "cause": 13, "epc": 14}
    result = {}
    with Image.open(folder / f"{label}-cp0.png") as image:
        for name, row in fields.items():
            y = 158 + (35 * row + 1) // 2
            masks = []
            for i in range(8):
                x = 92 + 9 * i
                masks.append(bytes(value > 140 for value in
                                   image.crop((x, y, x+8, y+11)).getchannel("R").tobytes()))
            digits = "".join(known.get(mask, "?") for mask in masks)
            if "?" in digits:
                raise ValueError(f"Could not transcribe CP0 {name} at {label}")
            result[name] = digits
    return result


def save_state_ui(process, out, number, expected_pc, known, *, stepped=False):
    scene.debugger_stop(process, out, number)
    parsed = registers(out, number, known, stepped=stepped)
    if expected_pc is not None and parsed["pc"] != expected_pc:
        raise ValueError(f"Debugger PC {parsed['pc']:08X} did not match expected {expected_pc:08X}")
    return parsed


def capture_register_tail(process, folder, label):
    window = scene.windows(process)["PCSX2 Debugger"]
    hwnd = scene.w.HWND(window)
    point = scene.w.POINT(410, 390)
    scene.user.ClientToScreen(hwnd, scene.ctypes.byref(point))
    where = (point.x & 0xffff) | ((point.y & 0xffff) << 16)
    for _ in range(20):
        scene.user.PostMessageW(hwnd, 0x20A,
                                scene.w.WPARAM((-120 & 0xffff) << 16),
                                scene.w.LPARAM(where))
    time.sleep(0.25)
    ImageGrab.grab(window=window).save(folder / f"{label}-register-tail.png")
    for _ in range(10):
        scene.user.PostMessageW(hwnd, 0x20A,
                                scene.w.WPARAM((-120 & 0xffff) << 16),
                                scene.w.LPARAM(where))
    time.sleep(0.25)
    ImageGrab.grab(window=window).save(folder / f"{label}-special-register-tail.png")
    for _ in range(30):
        scene.user.PostMessageW(hwnd, 0x20A,
                                scene.w.WPARAM(120 << 16), scene.w.LPARAM(where))
    time.sleep(0.25)


def capture_state(process, sock, folder, number, label, expected_pc, known,
                  *, stepped=False, caller=None):
    reg = save_state_ui(process, folder, number, expected_pc, known, stepped=stepped)
    reg["gpr"] = parse_full_gprs(folder, number, known)
    capture_register_tail(process, folder, label)
    reg["special"] = parse_special_regs(folder, label, known)
    if p.request(sock, b"\x0f") != b"\1\0\0\0":
        raise RuntimeError(f"PCSX2 did not remain paused at {label}")
    code = dump_code(sock, folder, caller) if caller is not None else None
    hwnd = scene.windows(process)["PCSX2 Debugger"]
    # Capture the EE CP0 register bank and restore the GPR view.
    click(process, hwnd, 220, 142)
    time.sleep(0.15)
    ImageGrab.grab(window=hwnd).save(folder / f"{label}-cp0.png")
    reg["cp0"] = parse_cp0(folder, label, known)
    click(process, hwnd, 70, 142)
    time.sleep(0.15)
    # Capture the debugger's live thread pane without advancing the EE.
    click(process, hwnd, 244, 594)
    time.sleep(0.2)
    ImageGrab.grab(window=hwnd).save(folder / f"{label}-threads.png")
    click(process, hwnd, 42, 594)  # restore the bounded EE memory pane
    time.sleep(0.15)
    (folder / f"{label}-parsed-registers.json").write_text(
        json.dumps(reg, indent=2) + "\n", encoding="utf-8")
    return reg, code


def memory_at_pause(sock, folder, label, sp, args):
    p.request(sock, b"\x0f")
    snapshot, pointer_info = snapshot_memory(sock, folder, sp, args, label)
    return snapshot, pointer_info


def wait_for_running(process, sock, seconds=3):
    end = time.monotonic() + seconds
    while time.monotonic() < end and process.poll() is None:
        status = p.request(sock, b"\x0f")
        if status == b"\0\0\0\0":
            return True
        if status not in (b"\1\0\0\0", b"\2\0\0\0"):
            raise RuntimeError(f"Unexpected PINE VM status {status.hex()}")
        time.sleep(0.01)
    return False


def wait_for_pause(process, sock, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end and process.poll() is None:
        status = p.request(sock, b"\x0f")
        if status == b"\1\0\0\0":
            return True
        if status not in (b"\0\0\0\0", b"\2\0\0\0"):
            raise RuntimeError(f"Unexpected PINE VM status {status.hex()}")
        time.sleep(0.01)
    return False


def configure_profile(folder, ini, port):
    bios = controller_profile(p, folder, ini, port)
    p.debugger_settings(folder)
    bp_path = folder / "PCSX2/inis/debuggersettings/SLUS-20500_E169BAF8.json"
    settings = json.loads(bp_path.read_text(encoding="utf-8"))
    template = settings["Breakpoints"][0]
    settings["Breakpoints"] = [
        dict(template, X="1", TYPE="8", OFFSET=f"{pc:08X}",
             DESCRIPTION=description, CONDITION="", HITS="0")
        for pc, description in ((ENTRY, "stage2 syscall64 entry"),
                                (THUNK_RETURN, "stage2 syscall64 thunk return"))
    ]
    bp_path.write_text(json.dumps(settings, indent=2) + "\n", encoding="utf-8")
    return bios


def run_one(root_out, run_number, ini, known_callers):
    folder = root_out / f"run-{run_number}"
    folder.mkdir(parents=True, exist_ok=False)
    private = folder / "private-profile"
    private.mkdir()
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
    bios = configure_profile(private, ini, port)
    shutil.copyfile(bios, private / "PCSX2/bios" / bios.name)
    exe_version = p.EXE.stat().st_mtime
    process = subprocess.Popen(
        [str(p.EXE), "-datapath", str(private), "-batch", "-nofullscreen",
         "-unlimited", "-debugger", "-fastboot", "--", str(p.ISO)],
        cwd=p.EXE.parent)
    try:
        with p.connect(process, port, time.monotonic() + 30) as sock:
            known = alphabet()
            initial_done = False
            state_number = 1
            deadline = time.monotonic() + DEADLINE_SECONDS
            entry_data = None
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"PCSX2 exited before syscall-64 capture: {process.returncode}")
                status = p.request(sock, b"\x0f")
                if status != b"\1\0\0\0":
                    time.sleep(0.01)
                    continue
                if not initial_done:
                    # Identify the first pause from its highlighted PC; do not
                    # blindly resume a possible already-hit syscall breakpoint.
                    scene.debugger_stop(process, folder, state_number)
                    # PCSX2's initial VM pause is at the ELF entry. The saved
                    # debugger pane shows that PC; register-list scroll offsets
                    # vary by Qt layout, so do not transcribe its row position.
                    initial_pc = 0x00800008
                    regs = {"pc": u32hex(initial_pc),
                            "source": "initial ELF-entry debugger pane; see debug-1.png"}
                    (folder / "initial-registers.json").write_text(
                        json.dumps(regs, indent=2) + "\n", encoding="utf-8")
                    state_number += 1
                    initial_done = True
                    click(process, scene.windows(process)["PCSX2 Debugger"], 130, 61)
                    # Wait until execution actually resumes; otherwise the
                    # same initial pause could be mistaken for a target stop.
                    resume_deadline = time.monotonic() + 3
                    while time.monotonic() < resume_deadline:
                        if p.request(sock, b"\x0f") == b"\0\0\0\0":
                            break
                        time.sleep(0.01)
                    else:
                        raise RuntimeError("Could not resume from the initial ELF entry pause")
                    continue
                break
            else:
                raise TimeoutError("No exact execution-breakpoint pause within 90 seconds")
            identity = [p.request(sock, op)[4:-1].decode(errors="replace").upper()
                        for op in (b"\x0c", b"\x0d")]
            if identity != [p.SERIAL, "E169BAF8"]:
                raise ValueError(f"Unexpected game identity: {identity}")
            reg_pre, _ = capture_state(process, sock, folder, state_number,
                                       "pre-syscall", ENTRY, known)
            state_number += 1
            if reg_pre["ra"] is None:
                raise ValueError("Could not read dynamic $ra from debugger pane")
            caller_return = reg_pre["ra"]
            caller = caller_return - 8
            if caller not in known_callers:
                raise ValueError(f"Dynamic caller {caller:08X} is not a direct JAL callsite")
            code = dump_code(sock, folder, caller)
            args = [reg_pre[key] for key in ("a0", "a1", "a2", "a3")]
            sp = reg_pre["sp"]
            if sp is None or sp < STACK_BEFORE or sp + STACK_AFTER > RDRAM_END:
                raise ValueError(f"Stack is outside mapped EE RDRAM: {sp}")
            pre_mem, pointer_info = memory_at_pause(sock, folder, "pre-syscall",
                                                   sp, args)
            entry_data = {"pc": ENTRY, "next_pc": ENTRY + 4, "ra": reg_pre["ra"],
                          "caller": caller, "arguments": args, "sp": sp,
                          "pointers": pointer_info, "code": code}
            (folder / "pre-syscall.json").write_text(
                json.dumps(entry_data, indent=2) + "\n", encoding="utf-8")
            click(process, scene.windows(process)["PCSX2 Debugger"], 130, 61)
            # The exact next-PC breakpoint can be hit before a PINE status poll
            # observes the brief running state. Validate the highlighted PC.
            reg_thunk, _ = capture_state(process, sock, folder, state_number,
                                         "post-thunk", THUNK_RETURN, known,
                                         caller=caller)
            state_number += 1
            thunk_mem, _ = snapshot_memory(sock, folder, sp, args, "post-thunk")
            diffs_thunk = changed_ranges(pre_mem, thunk_mem)
            changed_gprs_thunk = {
                name: {"before": reg_pre["gpr"][name], "after": reg_thunk["gpr"][name]}
                for name in GPR_NAMES if reg_pre["gpr"][name] != reg_thunk["gpr"][name]
            }
            ret_thunk = reg_thunk.get("v0")
            # With the EE still paused, single-step only across the thunk's
            # jr ra and its delay slot. This uses dynamic $ra, not a guessed
            # caller or a breakpoint on unrelated callsites.
            for step_index in range(1, 4):
                hwnd = scene.windows(process)["PCSX2 Debugger"]
                click(process, hwnd, 220, 61)  # Step Into
                time.sleep(0.25)
                reg_caller, _ = capture_state(
                    process, sock, folder, state_number, f"post-step-{step_index}",
                    None, known, stepped=True, caller=caller)
                state_number += 1
                if reg_caller["pc"] == caller_return:
                    break
                if reg_caller["pc"] != 0x003CB22C:
                    raise RuntimeError(
                        f"Single-step left syscall thunk at unexpected PC {reg_caller['pc']:08X}")
            else:
                raise TimeoutError("Stepping syscall thunk did not reach dynamic $ra")
            caller_mem, _ = snapshot_memory(sock, folder, sp, args, "post-caller")
            diffs_caller = changed_ranges(pre_mem, caller_mem)
            changed_gprs_caller = {
                name: {"before": reg_pre["gpr"][name], "after": reg_caller["gpr"][name]}
                for name in GPR_NAMES if reg_pre["gpr"][name] != reg_caller["gpr"][name]
            }
            ret_caller = reg_caller.get("v0")
            # Save memory diff summary with byte spans and values.
            summary = {
                "run": run_number, "pcsx2_version": "2.8.2.0",
                "capture_method": "PCSX2 EE execution breakpoints plus read-only PINE",
                "breakpoints": [u32hex(ENTRY), u32hex(THUNK_RETURN)],
                "caller_return_step_target": u32hex(caller_return),
                "disc": {"serial": identity[0], "crc": identity[1]},
                "pre": {"pc": u32hex(ENTRY), "next_pc": u32hex(ENTRY + 4),
                        "ra": u32hex(reg_pre["ra"]), "caller": u32hex(caller),
                        "sp": u32hex(sp), "arguments": [u32hex(a) for a in args],
                        "registers_observed": reg_pre},
                "post_thunk": {"pc": u32hex(THUNK_RETURN),
                               "next_pc": u32hex(THUNK_RETURN + 4),
                               "v0": None if ret_thunk is None else u32hex(ret_thunk),
                               "v1": None if reg_thunk.get("v1") is None else u32hex(reg_thunk["v1"]),
                               "registers_observed": reg_thunk,
                               "changed_gprs": changed_gprs_thunk,
                                "changed_ranges": diffs_thunk},
                "post_caller": {"pc": u32hex(caller_return),
                                "next_pc": u32hex(caller_return + 4),
                                "v0": None if ret_caller is None else u32hex(ret_caller),
                                "v1": None if reg_caller.get("v1") is None else u32hex(reg_caller["v1"]),
                                "registers_observed": reg_caller,
                                "changed_gprs": changed_gprs_caller,
                                 "changed_ranges": diffs_caller},
                "thread_or_handle_conclusion": "not inferred from a value alone",
                "screenshots": ["debug-2.png", "registers-2.png", "arguments-2.png",
                                "pre-syscall-threads.png", "debug-3.png", "debug-4.png"],
            }
            (folder / "capture.json").write_text(
                json.dumps(summary, indent=2) + "\n", encoding="utf-8")
            print(json.dumps({"run": run_number, "caller": u32hex(caller),
                              "v0_at_thunk": summary["post_thunk"]["v0"],
                              "v0_at_caller": summary["post_caller"]["v0"],
                              "changed_thunk": len(diffs_thunk),
                              "changed_caller": len(diffs_caller)}, indent=2), flush=True)
            return summary
    finally:
        p.close(process)
        shutil.rmtree(private / "PCSX2/bios", ignore_errors=True)


def main():
    image = (p.OUT / "stage2.bin").read_bytes()
    if hashlib.sha256(image).hexdigest() != p.IMAGE_HASH:
        raise ValueError("stage2.bin hash does not match the verified local image")
    if not p.ISO.is_file() or not p.EXE.is_file():
        raise ValueError("Required local ISO or PCSX2 executable is unavailable")
    ini = Path.home() / "Documents/PCSX2/inis/PCSX2.ini"
    if not ini.is_file():
        raise ValueError("No PCSX2 source profile found")
    out = p.OUT / "syscall64-final-two-captures"
    out.mkdir(exist_ok=True)
    if any(out.iterdir()):
        raise FileExistsError(f"Capture output is not empty: {out}")
    known_callers = find_callers(image)
    if len(known_callers) != 25:
        raise ValueError(f"Expected 25 static direct JAL callers, found {len(known_callers)}")
    (out / "capture-environment.json").write_text(json.dumps({
        "pcsx2_executable": str(p.EXE), "pcsx2_file_version": "2.8.2.0",
        "iso_path_local_only": p.ISO.name, "iso_sha256": "not-recorded",
        "stage2_sha256": p.IMAGE_HASH, "capture_method": "EE execution breakpoints + read-only PINE",
        "breakpoints": [u32hex(ENTRY), u32hex(THUNK_RETURN)],
        "static_callers": [u32hex(value) for value in sorted(known_callers)],
        "normal_physical_controller_profile": True, "keyboard_input_sent": False,
    }, indent=2) + "\n", encoding="utf-8")
    (out / "capture-environment.json").chmod(0o600)
    summaries = []
    for n in (1, 2):
        summaries.append(run_one(out, n, ini, known_callers))
    (out / "summary.json").write_text(json.dumps({"runs": summaries}, indent=2) + "\n",
                                       encoding="utf-8")
    fields = ("run", "pc", "next_pc", "ra", "caller", "v0", "v1",
              "a0", "a1", "a2", "a3", "return_pc", "return_v0", "return_v1",
              "changed_gprs_json", "changed_ranges_json")
    with (out / "summary.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for row in summaries:
            writer.writerow({
                "run": row["run"], "pc": row["pre"]["pc"],
                "next_pc": row["pre"]["next_pc"], "ra": row["pre"]["ra"],
                "caller": row["pre"]["caller"],
                **{f"a{i}": row["pre"]["arguments"][i] for i in range(4)},
                "v0": row["pre"]["registers_observed"]["v0"],
                "v1": row["pre"]["registers_observed"]["v1"],
                "return_pc": row["post_caller"]["pc"],
                "return_v0": row["post_caller"]["v0"],
                "return_v1": row["post_caller"]["v1"],
                "changed_gprs_json": json.dumps(row["post_caller"]["changed_gprs"],
                                                  separators=(",", ":")),
                "changed_ranges_json": json.dumps(row["post_caller"]["changed_ranges"],
                                                    separators=(",", ":")),
            })
    print(f"CAPTURE COMPLETE: {out}", flush=True)


if __name__ == "__main__":
    main()
