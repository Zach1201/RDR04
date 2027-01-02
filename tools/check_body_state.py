#!/usr/bin/env python3
"""Replay captured EE body calls offline, comparing all 108 words bit for bit.

Pass body_state.jsonl or its directory. One JSON object per line, in capture
order. Repeat call (unique integer per invocation), counter (same EE tick),
manager, body and pc (function entry address, even on return) on both phases
"entry" and "return". words is a list of 108 uint32s starting at body+0,
including the table at +1AC. Addresses and words are integers or hex strings.
Optional record, holder, object and ms must be supplied on both rows if used.
Example metadata (append "words" to each; capture f12 bits at entry):
  {"phase":"entry","call":1,"counter":12,"manager":"DCB8B0","body":"DED660",
   "pc":"003EDD08","dt_bits":"3C888889"}
  {"phase":"return","call":1,"counter":12,"manager":"DCB8B0","body":"DED660",
   "pc":"003EDD08"}

003EDD08, 003EE270 and 003EDE40 require dt_bits; 003EFD88, 003F0048 and 003F0120
do not. 003ED3B8 is the constructor: +1AC is uninitialized on entry.
Entry may include seed (00770D30), body_slots {"24":..., "50":...}.
Only table 0050C868 has inferred slot defaults (003EDE40, 004BDA70).
Use stable, stopped snapshots. Sparse manual walks cannot establish calls.
Exit 0 exact matches, 1 differences, 2 incomplete evidence or errors.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
COUNT = 0x1B0 // 4
CONSTRUCTOR = 0x3ED3B8
TIMED = (0x3EDD08, 0x3EE270, 0x3EDE40)
SERVICES = (0x3EFD88, 0x3F0048, 0x3F0120)
FIELDS = {
    0x00: "mass", 0x04: "inverse_mass", 0x20: "linear_limit",
    0x24: "angular_limit", 0x108: "pending_flag", 0x1A0: "mode",
    0x1A4: "time_offset", 0x1A8: "maintenance_count", 0x1AC: "table",
}
for start, name, size in (
    (8, "inertia", 3), (0x14, "inverse_inertia", 3),
    (0x28, "momentum", 3), (0x34, "angular_momentum", 3),
    (0x40, "velocity", 3), (0x4C, "omega", 3), (0x60, "basis", 9),
    (0x84, "position", 3), (0x90, "force", 6), (0xA8, "impulse", 6),
    (0xC0, "shift", 3), (0xCC, "delta", 3), (0xD8, "total", 3),
    (0xE4, "published", 3), (0xF0, "pending", 6),
    (0x110, "solver", 36),
):
    for i in range(size):
        FIELDS[start + 4*i] = f"{name}[{i}]"


def uint(value, key, *, hex_ok=True):
    if hex_ok and isinstance(value, str) and re.fullmatch(r"(?:0[xX])?[0-9a-fA-F]{1,8}", value):
        value = int(value, 16)
    if type(value) is not int or not 0 <= value <= 0xFFFFFFFF:
        raise ValueError(f"missing or invalid uint32 {key}")
    return value


def pointer(value, key, size=4):
    addr = uint(value, key)
    if not addr or addr % 4 or addr > 0x2000000 - size:
        raise ValueError(f"invalid EE pointer {key}={addr:08X}")
    return addr


def rows(path):
    with path.open(encoding="utf-8-sig") as stream:
        for line, raw in enumerate(stream, 1):
            try:
                row = json.loads(raw)
            except json.JSONDecodeError as exc:
                raise ValueError(f"{path}:{line}: {exc}") from exc
            if not isinstance(row, dict):
                raise ValueError(f"{path}:{line}: expected object")
            yield line, row


def manual(path):
    for line, row in rows(path):
        if not isinstance(row.get("examples"), list):
            raise ValueError(f"{path}:{line}: missing examples")
        for item in row.get("examples", []):
            if not isinstance(item, dict):
                raise ValueError(f"{path}:{line}: invalid example")
            body = uint(item.get("body"), "body")
            if body:
                print(f"Identity only: counter={row.get('counter')} manager={row.get('manager')} "
                      f"record={item.get('record')} body={body:08X} table={item.get('body_table')}")
    raise ValueError("records.jsonl has no call boundaries or body words; need body_state.jsonl")


def snapshot(row):
    for key in ("call", "counter", "ms", "counter_end"):
        if key in ("call", "counter") or key in row:
            row[key] = uint(row.get(key), key, hex_ok=False)
    if row.get("counter_end", row["counter"]) != row["counter"]:
        raise ValueError("counter changed during snapshot")
    for key in ("manager", "body", "pc", "record", "holder", "object"):
        if key in ("manager", "body", "pc") or key in row:
            row[key] = pointer(row.get(key), key, COUNT*4 if key == "body" else 4)
    words = row.get("words")
    if not isinstance(words, list) or len(words) != COUNT:
        raise ValueError(f"need exactly {COUNT} body words")
    row["words"] = [uint(w, f"word +0x{i*4:03X}") for i, w in enumerate(words)]
    if row["pc"] == CONSTRUCTOR:
        if "stop_pc" in row:
            expected = 0x3ED3DC if row.get("phase") == "entry" else 0x3ED454
            row["stop_pc"] = uint(row["stop_pc"], "stop_pc")
            if row["stop_pc"] != expected:
                raise ValueError("unexpected constructor stop_pc")
        if row.get("phase") == "entry":
            # The first store installs the table, so its prior value is arbitrary.
            return row
    table = pointer(row["words"][-1], "table", 0x54)
    if uint(row.get("body_table", table), "body_table") != table:
        raise ValueError("body_table disagrees with +0x1AC")
    if table < row["body"] + COUNT*4 and row["body"] < table + 0x54:
        raise ValueError("table overlaps body")
    for addr in (0x770D30, 0x73BF58, 0x73BF5C, 0x73BF60):
        if row["body"] <= addr < row["body"] + COUNT*4 or table <= addr < table + 0x54:
            raise ValueError("body or table overlaps simulation globals")
    return row


def request(entry, after):
    for key in ("counter", "manager", "body", "pc", "record", "holder", "object"):
        if entry.get(key) != after.get(key):
            raise ValueError(f"{key} changed across call")
    if ("ms" in entry) != ("ms" in after) or entry.get("ms", 0) > after.get("ms", 0):
        raise ValueError("missing or reversed ms")
    pc = entry["pc"]
    if pc not in TIMED + SERVICES + (CONSTRUCTOR,):
        raise ValueError(f"unsupported PC {pc:08X}")
    dt = uint(entry.get("dt_bits"), "dt_bits") if pc in TIMED else 0
    if dt & 0x7F800000 == 0x7F800000:
        raise ValueError("nonfinite dt_bits")
    table = entry["words"][-1]
    slots = entry.get("body_slots", {})
    if not isinstance(slots, dict):
        raise ValueError("invalid body_slots")

    def slot(key, target):
        default = target if table == 0x50C868 else 0
        # Leave unsupported targets unmapped; fail only if actually invoked.
        return target if uint(slots.get(key, default), key) == target else 0

    args = [pc, entry["body"], dt, slot("24", 0x3EDE40), slot("50", 0x4BDA70),
            int("seed" in entry), uint(entry.get("seed", 0), "seed")]
    return " ".join(f"{w:08X}" for w in args + entry["words"]) + "\n"


def build(directory, arm64=False):
    zig = os.environ.get("ZIG") or shutil.which("zig")
    local = Path(tempfile.gettempdir()) / "opencode/zig-x86_64-windows-0.14.1/zig.exe"
    if not zig and local.is_file():
        zig = str(local)
    cc = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc")
    if not zig and (arm64 or not cc):
        raise OSError("set ZIG to a Zig executable" if arm64 else "set ZIG or CC to a host compiler executable")
    cmd = [zig, "cc"] if zig else [cc]
    exe = Path(directory).resolve() / ("body_replay.exe" if os.name == "nt" else "body_replay")
    if arm64:
        exe = Path(directory).resolve() / "body-replay.so"
        cmd += ["-target", "aarch64-linux-android", "-ffreestanding", "-fPIC",
                "-fno-stack-protector", "-shared", "-nostdlib", "-Wl,--no-undefined",
                "-Wl,-z,max-page-size=16384", "-Wl,--version-script=tools/geometry-probes.vers"]
    subprocess.run(cmd + ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                          "-ffp-contract=off", "-Inative", "native/lifecycle.c", "native/update.c",
                          "tools/body_replay.c", "native/simulation.c", "native/grid.c",
                          "-o", str(exe)] + ([] if arm64 else ["-lm"]), check=True, cwd=ROOT)
    return exe


def check_arm64(library, jobs, lines, *, probe="body"):
    from check_assets_arm import (DATA, RETURN, STACK, UC_ARCH_ARM64, UC_MODE_ARM,
                                  UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                                  UC_ARM64_REG_X0, Uc, load)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    header, count = {"body": (7, COUNT), "motion": (16, 4*COUNT),
                     "integrated": (16, 4*COUNT+8), "derived": (7, COUNT+8)}[probe]
    target = load(cpu, library)["probe_"+probe]
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(DATA, 4096, 3)
    cpu.mem_map(RETURN, 4096, 5)
    size = header + count
    for (entry, _, text), line in zip(jobs, lines, strict=True):
        packet = struct.pack(f"<{size}I", *(int(w, 16) for w in text.split()))
        cpu.mem_write(DATA, packet)
        cpu.reg_write(UC_ARM64_REG_LR, RETURN)
        cpu.reg_write(UC_ARM64_REG_SP, STACK+0x10000)
        cpu.reg_write(UC_ARM64_REG_X0, DATA)
        cpu.emu_start(target, RETURN, count=100000)
        status, *words = line.split()
        ok = status == "ok"
        expected = struct.pack(f"<{len(words)}I", *(int(w, 16) for w in words))
        if (cpu.reg_read(UC_ARM64_REG_PC) != RETURN or cpu.reg_read(UC_ARM64_REG_X0) != int(ok)
                or cpu.mem_read(DATA + (4*header if ok else 0), len(expected)) != expected):
            raise ValueError(f"ARM64 and host disagree at call={entry['call']}")
    print(f"Host and emulated ARM64 agree on {len(jobs)} call(s)")


def compare(path, exe=None, *, arm64=False, verify_pool=False):
    if path.is_dir():
        path = path / "body_state.jsonl"
        if not path.exists():
            return manual(path.with_name("records.jsonl"))
    if path.name == "records.jsonl":
        return manual(path)
    pending, seen, jobs = {}, set(), []
    stops = []
    for line, raw in rows(path):
        try:
            row = snapshot(raw)
            if verify_pool:
                stops.append(row)
            call = row["call"]
            if row.get("phase") == "entry" and call not in seen:
                seen.add(call)
                pending[call] = row
            elif row.get("phase") == "return" and call in pending:
                entry = pending.pop(call)
                jobs.append((entry, row, request(entry, row)))
            else:
                raise ValueError("duplicate, invalid phase or unmatched return")
        except ValueError as exc:
            raise ValueError(f"{path}:{line} call={raw.get('call')}: {exc}") from exc
    if pending:
        raise ValueError(f"missing return for call={next(iter(pending))}")
    if not jobs:
        raise ValueError("no paired body snapshots")
    if verify_pool:
        from capture_body_state import verify_pool as verify
        verify(path.parent, stops)
    with tempfile.TemporaryDirectory() as tmp:
        result = subprocess.run([exe or build(tmp)], input="".join(j[2] for j in jobs),
                                stdout=subprocess.PIPE, text=True, check=True)
        lines = result.stdout.splitlines()
        if len(lines) != len(jobs):
            raise ValueError("incomplete native output")
        if arm64:
            check_arm64(build(tmp, arm64=True), jobs, lines)
    missing = differences = False
    for (entry, after, _), line in zip(jobs, lines):
        label = ("call={call} counter={counter} manager={manager:08X} body={body:08X} "
                 "pc={pc:08X}").format(**entry)
        status, *words = line.split()
        if status == "rejected":
            address = int(words[0], 16)
            why = f"unmapped read/unsupported target at {words[0]}" if address else "native rejection"
            if address == 0x770D30:
                why = "missing entry seed at 00770D30"
            print(f"INCOMPLETE {label}: {why}")
            missing = True
            continue
        if status != "ok" or len(words) != COUNT:
            raise ValueError("invalid native output")
        mismatches = []
        for i, (actual, value) in enumerate(zip(after["words"], words)):
            native = int(value, 16)
            if actual != native:
                off = i*4
                field = FIELDS.get(off, "unknown")
                detail = (f"  +0x{off:03X} {field} entry={entry['words'][i]:08X} "
                          f"captured={actual:08X} native={native:08X}")
                if "[" in field or field in ("mass", "inverse_mass", "time_offset",
                                              "linear_limit", "angular_limit"):
                    a, b = struct.unpack("<ff", struct.pack("<II", actual, native))
                    detail += f" ({a:.9g} vs {b:.9g})"
                mismatches.append(detail)
        if mismatches:
            print(f"DIFF {label}", *mismatches, sep="\n")
            differences = True
        else:
            print(f"MATCH {label} ({COUNT} words)")
    return 2 if missing else int(differences)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--arm64", action="store_true", help="also check the freestanding ARM64 probe with Zig and Unicorn")
    parser.add_argument("--verify-pool", action="store_true", help="verify the six PCSX2 pool constructor register panes")
    args = parser.parse_args(argv)
    try:
        return compare(args.capture, arm64=args.arm64, verify_pool=args.verify_pool)
    except (OSError, ValueError, ImportError, subprocess.CalledProcessError) as exc:
        print(f"INCOMPLETE: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
