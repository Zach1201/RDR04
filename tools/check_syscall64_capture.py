"""Validate and normalize the bounded live syscall-64 PCSX2 captures.

This consumes only the targeted screenshots, JSON and EE memory ranges saved
by capture_syscall64.py. It never launches PCSX2 or reads the local ISO.
"""
import argparse
import csv
import json
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from physics_panes import alphabet, cells

GPRS = ("zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
        "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra")


def fail(message):
    raise ValueError(message)


def transcribe_tail(path, known):
    from PIL import Image
    result = {}
    with Image.open(path) as image:
        for name, row in (("hi", 13), ("lo", 14)):
            digits = "".join(known.get(mask, "?") for mask in cells(image, row))
            if "?" in digits:
                fail(f"Unrecognized {name.upper()} glyphs in {path.name}")
            result[name] = digits
    result["hi1"] = None
    result["lo1"] = None
    result["hi1_lo1_status"] = "not exposed by the PCSX2 2.8.2 EE register pane"
    return result


def ranges_equal(folder, before_name, after_name, size):
    before = (folder / before_name).read_bytes()
    after = (folder / after_name).read_bytes()
    if len(before) != size or len(after) != size:
        fail(f"Unexpected targeted dump size: {before_name}/{after_name}")
    return before == after


def validate_run(folder, row, known_callers):
    run = row["run"]
    if row["pre"]["pc"] != "003CB224" or row["pre"]["next_pc"] != "003CB228":
        fail(f"run-{run}: pre-syscall PC mismatch")
    if row["post_thunk"]["pc"] != "003CB228":
        fail(f"run-{run}: thunk continuation not captured")
    caller = row["pre"]["caller"]
    ra = row["pre"]["ra"]
    if int(ra, 16) - 8 != int(caller, 16) or caller not in known_callers:
        fail(f"run-{run}: dynamic RA does not identify a known direct JAL caller")
    if row["post_caller"]["pc"] != ra:
        fail(f"run-{run}: single-step did not land at dynamic RA")
    if row["pre"]["registers_observed"]["gpr"]["v1"] != "00000040":
        fail(f"run-{run}: syscall number register does not show 64")
    if len(row["pre"]["registers_observed"]["gpr"]) != 32:
        fail(f"run-{run}: incomplete GPR register snapshot")
    for phase in ("pre", "post_thunk", "post_caller"):
        regs = row[phase]["registers_observed"]
        if len(regs["gpr"]) != 32 or set(regs["gpr"]) != set(GPRS):
            fail(f"run-{run}: invalid GPR fields at {phase}")
        if set(regs["cp0"]) != {"count", "status", "cause", "epc"}:
            fail(f"run-{run}: missing CP0 state at {phase}")
        tail_label = {"pre": "pre-syscall", "post_thunk": "post-thunk",
                      "post_caller": "post-step-1"}[phase]
        regs["special"] = transcribe_tail(
            folder / f"{tail_label}-register-tail.png", alphabet())
    if row["post_thunk"]["v0"] != "00000000" or row["post_caller"]["v0"] != "00000000":
        fail(f"run-{run}: returned v0 differs from recorded value")
    if row["post_thunk"]["changed_ranges"] or row["post_caller"]["changed_ranges"]:
        fail(f"run-{run}: unexpected reported memory changes")
    if row["post_thunk"]["changed_gprs"] != row["post_caller"]["changed_gprs"]:
        fail(f"run-{run}: GPR changes differ between thunk return and caller return")

    pre = json.loads((folder / "pre-syscall.json").read_text(encoding="utf-8"))
    sp = int(row["pre"]["sp"], 16)
    if pre["sp"] != sp or pre["caller"] != int(caller, 16):
        fail(f"run-{run}: raw PINE metadata does not match debugger snapshot")
    if pre["arguments"] != [int(v, 16) for v in row["pre"]["arguments"]]:
        fail(f"run-{run}: raw PINE arguments do not match register screenshot")
    if not ranges_equal(folder, "pre-syscall-stack.bin", "post-thunk-stack.bin", 0x160):
        fail(f"run-{run}: stack changed through syscall return")
    if not ranges_equal(folder, "pre-syscall-stack.bin", "post-caller-stack.bin", 0x160):
        fail(f"run-{run}: stack changed through caller return")
    pointers = pre["pointers"]
    if not pointers.get("a0", {}).get("valid") or not pointers.get("a2", {}).get("valid"):
        fail(f"run-{run}: expected stack or KSEG0 pointer was not dumped")
    for arg, info in pointers.items():
        if not info.get("valid"):
            continue
        before = info["dump"]
        for stage in ("post-thunk", "post-caller"):
            after = before.replace("pre-syscall-", stage + "-")
            if not ranges_equal(folder, before, after, 0x100):
                fail(f"run-{run}: pointed-to range {arg} changed at {stage}")
    caller_words = (folder / "code-caller.txt").read_text(encoding="ascii").splitlines()
    call_instruction = f"{caller}: 0C0F2C88"
    if call_instruction not in caller_words:
        fail(f"run-{run}: captured caller words do not contain jal to syscall thunk")

    # Update the raw register snapshot with the explicitly transcribed HI/LO
    # rows and explicitly unavailable HI1/LO1 fields; never synthesize values.
    for phase, filename in (("pre", "pre-syscall-parsed-registers.json"),
                            ("post_thunk", "post-thunk-parsed-registers.json"),
                            ("post_caller", "post-step-1-parsed-registers.json")):
        path = folder / filename
        parsed = json.loads(path.read_text(encoding="utf-8"))
        parsed["special"] = row[phase]["registers_observed"]["special"]
        path.write_text(json.dumps(parsed, indent=2) + "\n", encoding="utf-8")
    (folder / "capture.json").write_text(json.dumps(row, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture_dir", type=Path)
    args = parser.parse_args()
    folder = args.capture_dir.resolve()
    environment = json.loads((folder / "capture-environment.json").read_text(encoding="utf-8"))
    known_callers = set(environment["static_callers"])
    summary_path = folder / "summary.json"
    summary = json.loads(summary_path.read_text(encoding="utf-8"))
    runs = summary["runs"]
    if [row["run"] for row in runs] != [1, 2]:
        fail("Expected exactly two clean-boot captures")
    for row in runs:
        validate_run(folder / f"run-{row['run']}", row, known_callers)
    left, right = runs
    for key in ("caller", "sp", "arguments"):
        if left["pre"][key] != right["pre"][key]:
            fail(f"Boots differ in {key}; do not join them")
    if left["pre"]["registers_observed"]["gpr"] != right["pre"]["registers_observed"]["gpr"]:
        fail("Pre-syscall GPR states differ between runs")
    if left["post_caller"]["registers_observed"]["gpr"] != right["post_caller"]["registers_observed"]["gpr"]:
        fail("Post-call GPR states differ between runs")
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

    fields = ("run", "pc", "next_pc", "ra", "caller", "v0", "v1",
              "a0", "a1", "a2", "a3", "return_pc", "return_v0", "return_v1",
              "changed_gprs_json", "changed_ranges_json")
    with (folder / "summary.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for row in runs:
            writer.writerow({
                "run": row["run"], "pc": row["pre"]["pc"],
                "next_pc": row["pre"]["next_pc"], "ra": row["pre"]["ra"],
                "caller": row["pre"]["caller"],
                **{f"a{i}": row["pre"]["arguments"][i] for i in range(4)},
                "v0": row["pre"]["registers_observed"]["gpr"]["v0"],
                "v1": row["pre"]["registers_observed"]["gpr"]["v1"],
                "return_pc": row["post_caller"]["pc"],
                "return_v0": row["post_caller"]["v0"],
                "return_v1": row["post_caller"]["v1"],
                "changed_gprs_json": json.dumps(row["post_caller"]["changed_gprs"],
                                                  separators=(",", ":")),
                "changed_ranges_json": json.dumps(row["post_caller"]["changed_ranges"],
                                                    separators=(",", ":")),
            })
    print("PASS: two isolated boots; exact syscall-64 and thunk-return pauses; "
          "dynamic caller/RA verified; targeted memory dumps and diffs checked")
    print(f"Caller 0x{left['pre']['caller']}; RA 0x{left['pre']['ra']}; "
          f"v0 return 0x{left['post_caller']['v0']}; HI/LO captured; "
          "HI1/LO1 unavailable in PCSX2 debugger view")
    print(folder)


if __name__ == "__main__":
    main()
