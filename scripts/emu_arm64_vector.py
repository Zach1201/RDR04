#!/usr/bin/env python3
"""Run the emulated Android AArch64 vector fixtures under Unicorn.

The project's Windows validation uses tools/check_assets_arm.py for this.  The
module is not part of the bundle, so this local runner loads the ET_DYN object
built by `zig cc -target aarch64-linux-android`, applies its relative
relocations and calls the probe entry points with the shared-memory ABI.

Usage: python3 -I emu_arm64_vector.py <libvector-check.so> <fixtures.json> <expected.json> [unicorn-dir]
"""
import json
import struct
import sys

if len(sys.argv) > 4:
    sys.path.insert(0, sys.argv[4])
import unicorn  # noqa: E402
from unicorn import arm64_const as A  # noqa: E402

CASE = struct.Struct("<2I32I")
RESULT = struct.Struct("<4I")
BASE, DATA, STACK, RETURN, PAGE = 0x10000000, 0x20000000, 0x30000000, 0x40000000, 0x1000


def load(cpu, blob):
    """Map PT_LOAD segments and apply R_AARCH64_RELATIVE relocations."""
    phoff = struct.unpack_from("<Q", blob, 0x20)[0]
    phentsize, phnum = struct.unpack_from("<HH", blob, 0x36)
    relocs = 0
    dynamic = None
    for i in range(phnum):
        p_type, p_flags, p_offset, p_vaddr, _, p_filesz, p_memsz, _ = struct.unpack_from("<IIQQQQQQ", blob, phoff + i * phentsize)
        if p_type == 2:
            dynamic = (p_vaddr, p_filesz, p_offset)
            continue
        if p_type != 1:
            continue
        start = (BASE + p_vaddr) & ~(PAGE - 1)
        end = (BASE + p_vaddr + p_memsz + PAGE - 1) & ~(PAGE - 1)
        try:
            cpu.mem_map(start, end - start, 7)
        except unicorn.UcError:
            pass
        cpu.mem_write(BASE + p_vaddr, blob[p_offset:p_offset + p_filesz])
    # Walk the dynamic table for DT_RELA / DT_RELASZ when there is one.
    tags = struct.unpack_from("<%dQ" % (dynamic[1] // 8), blob, dynamic[2]) if dynamic else []
    rela = relasz = None
    for i in range(0, len(tags) - 1, 2):
        if tags[i] == 7:
            rela = tags[i + 1]
        if tags[i] == 8:
            relasz = tags[i + 1]
    # Convert vaddr to file offset through the program headers.
    def vaddr_to_off(v):
        for i in range(phnum):
            p_type, _, p_offset, p_vaddr, _, p_filesz, _, _ = struct.unpack_from("<IIQQQQQQ", blob, phoff + i * phentsize)
            if p_type == 1 and p_vaddr <= v < p_vaddr + p_filesz:
                return v - p_vaddr + p_offset
        raise ValueError("vaddr not mapped")
    tags = dict(zip(tags[0::2], tags[1::2]))
    shoff = struct.unpack_from("<Q", blob, 0x28)[0]
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", blob, 0x3A)
    sections = [struct.unpack_from("<IIQQQQIIQQ", blob, shoff + i * shentsize) for i in range(shnum)]
    names_off = sections[shstrndx][4]

    def section(name):
        for sh in sections:
            if blob[names_off + sh[0]:names_off + sh[0] + len(name) + 1] == name + b"\0":
                return sh
        return None

    symtab, strtab = section(b".symtab"), section(b".strtab")
    if symtab is not None:
        # Static link: the regular symbol table names every probe.
        so, st, syment, count = symtab[4], strtab[4], symtab[9], symtab[5] // symtab[9]
        strsz = strtab[5]
    else:
        so, st = vaddr_to_off(tags[6]), vaddr_to_off(tags[5])
        syment, strsz = tags[11], tags[10]
        count = struct.unpack_from("<II", blob, vaddr_to_off(tags[4]))[1]
    symbols, values = {}, []
    for i in range(count):
        st_name, st_info, _, _, st_value, _ = struct.unpack_from("<IBBHQQ", blob, so + i * syment)
        values.append(st_value)
        if not st_info or st_name >= strsz or not st_value:
            continue
        end = blob.index(b"\0", st + st_name)
        symbols[blob[st + st_name:end].decode()] = BASE + st_value
    if tags.get(7) is not None:
        off = vaddr_to_off(tags[7])
        for i in range(tags[8] // 24):
            r_offset, r_info, r_addend = struct.unpack_from("<QQq", blob, off + i * 24)
            kind, index = r_info & 0xFFFFFFFF, r_info >> 32
            if kind == 1027:      # R_AARCH64_RELATIVE
                value = BASE + r_addend
            elif kind in (1025, 1026):  # GLOB_DAT / JUMP_SLOT: local symbols only
                value = BASE + values[index]
            else:
                raise NotImplementedError("relocation type %d" % kind)
            cpu.mem_write(BASE + r_offset, struct.pack("<Q", value))
            relocs += 1
    return symbols, relocs


def main():
    blob = open(sys.argv[1], "rb").read()
    cases = json.load(open(sys.argv[2]))
    expected = json.load(open(sys.argv[3]))
    cpu = unicorn.Uc(unicorn.UC_ARCH_ARM64, unicorn.UC_MODE_ARM)
    symbols, relocs = load(cpu, blob)
    cpu.mem_map(DATA, PAGE, 3)
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(RETURN, PAGE, 3)
    failures = 0

    def entry(name, a0=0, a1=0):
        cpu.reg_write(A.UC_ARM64_REG_SP, STACK + 0x10000)
        cpu.reg_write(A.UC_ARM64_REG_LR, RETURN)
        cpu.reg_write(A.UC_ARM64_REG_X0, a0)
        cpu.reg_write(A.UC_ARM64_REG_X1, a1)
        cpu.emu_start(symbols[name], RETURN, count=1000000)
        if cpu.reg_read(A.UC_ARM64_REG_PC) != RETURN:
            raise RuntimeError("instruction budget exhausted in " + name)
        import ctypes
        return ctypes.c_int(cpu.reg_read(A.UC_ARM64_REG_X0)).value

    for index, (case, want) in enumerate(zip(cases, expected)):
        words = []
        for v in case["in"]:
            words += v if v else [0, 0, 0, 0]
        cpu.mem_write(DATA, CASE.pack(case["kind"], 1 if case.get("g_null") else 0, *words))
        cpu.mem_write(DATA + 0x400, b"\xCC" * RESULT.size)
        try:
            status = entry("probe_vector", DATA, DATA + 0x400)
        except unicorn.UcError as exc:
            failures += 1
            print(f"FAIL case {index}: {exc} at pc {cpu.reg_read(A.UC_ARM64_REG_PC):#x}")
            continue
        code, *outs = RESULT.unpack(bytes(cpu.mem_read(DATA + 0x400, RESULT.size)))
        ok = status == 0 and code == want["code"] and (want["code"] != 0 or outs == want["out"])
        if not ok:
            failures += 1
            if failures <= 5:
                print(f"FAIL case {index}: status {status} code {code} want {want['code']} out {outs} want {want['out']}")
    malformed = entry("probe_vector_malformed")
    if malformed:
        failures += malformed
        print("FAIL malformed checks:", malformed)
    print(f"arm64: {len(expected)} cases, {relocs} relative relocations, failures {failures}")
    raise SystemExit(1 if failures else 0)


if __name__ == "__main__":
    main()
