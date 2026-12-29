"""Compare the recovered 0014D6E0 / 0014D8C0 translation with EE fixtures.

Usage: py -3 -B tools/check_vector.py [fixtures.json] [expected.json] [library]

fixtures.json holds the inputs (EE argument order, raw float bits).
expected.json holds the same cases with the guest's return code and output
words, produced by executing the EE instruction stream (tools/validate_vector.ps1;
scripts/ee_ref_14d6e0.py reproduces it locally).  The host build runs through
ctypes.  When the Unicorn helper is importable, the emulated AArch64 build runs
the same fixtures through the shared-memory test ABI.
"""
import ctypes
import json
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "analysis"
CASE = struct.Struct("<2I32I")      # kind, g_null, in[8][4]
RESULT = struct.Struct("<4I")       # code, out[3]
failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
        print("FAIL:", message)


def packet(case):
    words = []
    for v in case["in"]:
        words += v if v else [0, 0, 0, 0]
    return CASE.pack(case["kind"], 1 if case.get("g_null") else 0, *words)


def compare(index, status, code, words, want):
    check(status == 0, f"case {index}: probe status {status}")
    check(code == want["code"], f"case {index}: code {code}, expected {want['code']}")
    if want["code"] == 0:
        check(words == want["out"], f"case {index}: outputs {words}, expected {want['out']}")


def host_cases(lib, cases, expected):
    for index, (case, want) in enumerate(zip(cases, expected)):
        check(case["in"] == want["in"], f"case {index}: fixture mismatch")
        out = ctypes.create_string_buffer(RESULT.size)
        status = lib.probe_vector(ctypes.create_string_buffer(packet(case), CASE.size), out)
        code, *words = RESULT.unpack(out.raw)
        compare(index, status, code, words, want)
    check(lib.probe_vector_malformed() == 0, "host malformed-input checks")


def arm64_cases(cases, expected):
    from check_assets_arm import (DATA, RETURN, STACK, UC_ARCH_ARM64, UC_MODE_ARM,
                                  UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                                  UC_ARM64_REG_X0, Uc, check as arch_check, load)
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    symbols = load(cpu, "libvector-check.so")
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(DATA, 0x1000, 3)
    cpu.mem_map(RETURN, 4096, 5)

    def entry(name):
        cpu.reg_write(UC_ARM64_REG_SP, STACK + 0x10000)
        cpu.reg_write(UC_ARM64_REG_LR, RETURN)
        cpu.emu_start(symbols[name], RETURN, count=100000)
        arch_check(cpu.reg_read(UC_ARM64_REG_PC) == RETURN, "vector instruction limit")
        return ctypes.c_int(cpu.reg_read(UC_ARM64_REG_X0)).value

    for index, (case, want) in enumerate(zip(cases, expected)):
        cpu.mem_write(DATA, packet(case))
        cpu.reg_write(UC_ARM64_REG_X0, DATA)
        cpu.reg_write(UC_ARM64_REG_X0 + 1, DATA + 0x400)
        status = entry("probe_vector")
        code, *words = RESULT.unpack(bytes(cpu.mem_read(DATA + 0x400, RESULT.size)))
        compare(index, status, code, words, want)
    check(entry("probe_vector_malformed") == 0, "arm64 malformed-input checks")


def main():
    fixtures = Path(sys.argv[1]) if len(sys.argv) > 1 else OUT / "vector-fixtures.json"
    expected = Path(sys.argv[2]) if len(sys.argv) > 2 else OUT / "vector-expected.json"
    library = Path(sys.argv[3]) if len(sys.argv) > 3 else OUT / "vector-test.dll"
    cases, want = json.loads(fixtures.read_text()), json.loads(expected.read_text())
    if len(cases) != len(want) or not cases:
        raise SystemExit("fixture count mismatch")
    host_cases(ctypes.CDLL(str(library)), cases, expected=want)
    try:
        import check_assets_arm  # noqa: F401
    except ImportError:
        check_assets_arm = None
    if check_assets_arm is not None:
        arm64_cases(cases, want)
    codes = {}
    for case in want:
        key = (case["kind"], case["code"])
        codes[key] = codes.get(key, 0) + 1
    print(f"{len(want)} vector cases; codes {sorted(codes.items())}; failures {len(failures)}")
    if failures:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
