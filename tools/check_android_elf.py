#!/usr/bin/env python3
"""Offline structural checks for Android AArch64 ELF deliverables.

This intentionally uses only Python's standard library; it does not execute or
load any ELF file. The dynamic symbol table and dynamic segment are read
 directly so the check also works when nonessential section names are stripped.
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

ELF_MAGIC = b"\x7fELF"
ELFCLASS64 = 2
ELFDATA2LSB = 1
EV_CURRENT = 1
EM_AARCH64 = 183
ET_EXEC = 2
ET_DYN = 3
PT_LOAD = 1
PT_DYNAMIC = 2
SHT_DYNSYM = 11
STB_GLOBAL = 1
STB_WEAK = 2
STT_FUNC = 2
STV_DEFAULT = 0
DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_STRSZ = 10

PUBLIC_EXPORTS = frozenset({
    "rdr_runtime_create",
    "rdr_runtime_step",
    "rdr_runtime_scene_query",
    "rdr_runtime_shutdown",
})


class ElfError(ValueError):
    """An ELF file is malformed or does not meet the requested contract."""


@dataclass(frozen=True)
class ProgramHeader:
    p_type: int
    p_flags: int
    p_offset: int
    p_vaddr: int
    p_filesz: int
    p_memsz: int
    p_align: int


@dataclass(frozen=True)
class SectionHeader:
    sh_type: int
    sh_offset: int
    sh_size: int
    sh_link: int
    sh_entsize: int


@dataclass
class ElfFile:
    path: Path
    data: bytes
    elf_type: int
    machine: int
    programs: list[ProgramHeader]
    sections: list[SectionHeader]

    @classmethod
    def read(cls, path: os.PathLike[str] | str) -> "ElfFile":
        source = Path(path)
        try:
            data = source.read_bytes()
        except OSError as exc:
            raise ElfError(f"cannot read {source}: {exc}") from exc
        if len(data) < 64:
            raise ElfError(f"{source}: truncated ELF header ({len(data)} bytes; need 64)")
        ident = data[:16]
        if ident[:4] != ELF_MAGIC:
            raise ElfError(f"{source}: not an ELF file")
        if ident[4] != ELFCLASS64:
            raise ElfError(f"{source}: expected ELFCLASS64 (64-bit)")
        if ident[5] != ELFDATA2LSB:
            raise ElfError(f"{source}: expected little-endian ELF data")
        if ident[6] != EV_CURRENT:
            raise ElfError(f"{source}: unsupported ELF identification version {ident[6]}")

        # ELF64 header after e_ident: type, machine, version, entry, phoff,
        # shoff, flags, ehsize, phentsize, phnum, shentsize, shnum, shstrndx.
        fields = struct.unpack_from("<HHIQQQIHHHHHH", data, 16)
        (elf_type, machine, version, _entry, phoff, shoff, _flags, ehsize,
         phentsize, phnum, shentsize, shnum, _shstrndx) = fields
        if version != EV_CURRENT or ehsize < 64:
            raise ElfError(f"{source}: invalid ELF header version/size")
        if phnum == 0xFFFF or (shnum == 0 and shoff != 0):
            raise ElfError(f"{source}: extended ELF header numbering is unsupported")
        if phnum and phentsize < 56:
            raise ElfError(f"{source}: invalid program-header entry size {phentsize}")
        if shnum and shentsize < 64:
            raise ElfError(f"{source}: invalid section-header entry size {shentsize}")
        cls._require_range(source, len(data), phoff, phentsize * phnum, "program-header table")
        cls._require_range(source, len(data), shoff, shentsize * shnum, "section-header table")

        programs: list[ProgramHeader] = []
        for index in range(phnum):
            offset = phoff + index * phentsize
            p_type, p_flags, p_offset, p_vaddr, _paddr, p_filesz, p_memsz, p_align = \
                struct.unpack_from("<IIQQQQQQ", data, offset)
            if p_filesz > p_memsz and p_type == PT_LOAD:
                raise ElfError(f"{source}: PT_LOAD[{index}] p_filesz exceeds p_memsz")
            if p_filesz:
                cls._require_range(source, len(data), p_offset, p_filesz,
                                   f"program segment {index}")
            programs.append(ProgramHeader(p_type, p_flags, p_offset, p_vaddr,
                                          p_filesz, p_memsz, p_align))

        sections: list[SectionHeader] = []
        for index in range(shnum):
            offset = shoff + index * shentsize
            (_name, sh_type, _flags, _addr, sh_offset, sh_size, sh_link,
             _info, _align, sh_entsize) = struct.unpack_from("<IIQQQQIIQQ", data, offset)
            if sh_type != 8:  # SHT_NOBITS occupies no file bytes.
                cls._require_range(source, len(data), sh_offset, sh_size,
                                   f"section {index}")
            if sh_link >= shnum and sh_link != 0:
                raise ElfError(f"{source}: section {index} has invalid sh_link {sh_link}")
            sections.append(SectionHeader(sh_type, sh_offset, sh_size,
                                          sh_link, sh_entsize))
        return cls(source, data, elf_type, machine, programs, sections)

    @staticmethod
    def _require_range(path: Path, length: int, offset: int, size: int, label: str) -> None:
        if offset > length or size > length - offset:
            raise ElfError(f"{path}: truncated/out-of-range {label}")

    def dynamic_symbols(self) -> set[str]:
        names: set[str] = set()
        found = False
        for index, section in enumerate(self.sections):
            if section.sh_type != SHT_DYNSYM:
                continue
            found = True
            if section.sh_link >= len(self.sections) or section.sh_link == 0:
                raise ElfError(f"{self.path}: .dynsym section {index} has no string table")
            strings_section = self.sections[section.sh_link]
            if strings_section.sh_type != 3:  # SHT_STRTAB
                raise ElfError(f"{self.path}: .dynsym section {index} does not link to SHT_STRTAB")
            entry_size = section.sh_entsize or 24
            if entry_size < 24 or section.sh_size % entry_size:
                raise ElfError(f"{self.path}: malformed .dynsym section {index}")
            string_data = self.data[strings_section.sh_offset:
                                    strings_section.sh_offset + strings_section.sh_size]
            for offset in range(section.sh_offset, section.sh_offset + section.sh_size,
                                entry_size):
                name_offset, info, other, shndx, _value, _size = \
                    struct.unpack_from("<IBBHQQ", self.data, offset)
                binding, symbol_type, visibility = info >> 4, info & 0xF, other & 3
                if (shndx == 0 or binding not in (STB_GLOBAL, STB_WEAK) or
                        symbol_type != STT_FUNC or visibility != STV_DEFAULT):
                    continue
                name = self._string_at(string_data, name_offset, "dynamic symbol")
                if name:
                    names.add(name)
        if not found:
            raise ElfError(f"{self.path}: missing SHT_DYNSYM dynamic symbol table")
        return names

    def needed_libraries(self) -> list[str]:
        dynamic_segments = [p for p in self.programs if p.p_type == PT_DYNAMIC]
        if not dynamic_segments:
            return []
        if len(dynamic_segments) != 1:
            raise ElfError(f"{self.path}: expected at most one PT_DYNAMIC segment")
        dynamic = dynamic_segments[0]
        if dynamic.p_filesz % 16:
            raise ElfError(f"{self.path}: PT_DYNAMIC size is not a multiple of ELF64 Dyn size")
        tags: list[tuple[int, int]] = []
        terminated = False
        for offset in range(dynamic.p_offset, dynamic.p_offset + dynamic.p_filesz, 16):
            tag, value = struct.unpack_from("<qQ", self.data, offset)
            if tag == DT_NULL:
                terminated = True
                break
            tags.append((tag, value))
        if not terminated:
            raise ElfError(f"{self.path}: PT_DYNAMIC has no DT_NULL terminator")
        strtab = next((value for tag, value in tags if tag == DT_STRTAB), None)
        strsz = next((value for tag, value in tags if tag == DT_STRSZ), None)
        needed_offsets = [value for tag, value in tags if tag == DT_NEEDED]
        if not needed_offsets:
            return []
        if strtab is None or strsz is None:
            raise ElfError(f"{self.path}: DT_NEEDED entries lack DT_STRTAB/DT_STRSZ")
        str_offset = self._virtual_to_file(strtab, strsz)
        string_data = self.data[str_offset:str_offset + strsz]
        return [self._string_at(string_data, offset, "DT_NEEDED")
                for offset in needed_offsets]

    def _virtual_to_file(self, address: int, size: int) -> int:
        for segment in self.programs:
            if segment.p_type != PT_LOAD:
                continue
            if address >= segment.p_vaddr:
                delta = address - segment.p_vaddr
                if delta <= segment.p_filesz and size <= segment.p_filesz - delta:
                    return segment.p_offset + delta
        raise ElfError(f"{self.path}: dynamic string table is not backed by a PT_LOAD segment")

    def _string_at(self, table: bytes, offset: int, label: str) -> str:
        if offset < 0 or offset >= len(table):
            raise ElfError(f"{self.path}: {label} string offset {offset} is out of range")
        end = table.find(b"\0", offset)
        if end < 0:
            raise ElfError(f"{self.path}: unterminated {label} string")
        try:
            return table[offset:end].decode("ascii")
        except UnicodeDecodeError as exc:
            raise ElfError(f"{self.path}: non-ASCII {label} name") from exc


def _require(condition: bool, message: str) -> None:
    if not condition:
        raise ElfError(message)


def validate_elf(path: os.PathLike[str] | str, *, allowed_types: Iterable[int],
                 label: str) -> ElfFile:
    elf = ElfFile.read(path)
    _require(elf.machine == EM_AARCH64,
             f"{elf.path}: expected AArch64 (EM_AARCH64), got e_machine={elf.machine}")
    _require(elf.elf_type in set(allowed_types),
             f"{elf.path}: unexpected ELF type {elf.elf_type} for {label}")
    return elf


def validate_page_policy(elf: ElfFile, page_size: int) -> None:
    loads = [p for p in elf.programs if p.p_type == PT_LOAD]
    _require(bool(loads), f"{elf.path}: no PT_LOAD segments")
    for index, segment in enumerate(elf.programs):
        if segment.p_type != PT_LOAD:
            continue
        _require(segment.p_align >= page_size and segment.p_align > 0 and
                 segment.p_align & (segment.p_align - 1) == 0,
                 f"{elf.path}: PT_LOAD[{index}] p_align={segment.p_align:#x}; "
                 f"expected a power of two >= page size {page_size:#x}")
        _require(segment.p_vaddr % segment.p_align == segment.p_offset % segment.p_align,
                 f"{elf.path}: PT_LOAD[{index}] p_vaddr/p_offset are not congruent "
                 f"modulo p_align={segment.p_align:#x}")


def validate_artifacts(library_path: os.PathLike[str] | str,
                       static_smoke_path: os.PathLike[str] | str,
                       shared_smoke_path: os.PathLike[str] | str,
                       *, page_size: int = 16384,
                       shared_needed: str = "librdr_android.so") -> list[str]:
    _require(page_size > 0 and page_size & (page_size - 1) == 0,
             "page size must be a positive power of two")
    library = validate_elf(library_path, allowed_types=(ET_DYN,), label="shared library")
    validate_page_policy(library, page_size)
    exports = library.dynamic_symbols()
    missing = sorted(PUBLIC_EXPORTS - exports)
    _require(not missing, f"{library.path}: missing public C function export(s): {', '.join(missing)}")

    static_smoke = validate_elf(static_smoke_path, allowed_types=(ET_EXEC, ET_DYN),
                                label="static-linked smoke executable")
    validate_page_policy(static_smoke, page_size)
    static_needed = static_smoke.needed_libraries()
    _require(shared_needed not in static_needed,
             f"{static_smoke.path}: static smoke unexpectedly DT_NEEDEDs {shared_needed}")

    shared_smoke = validate_elf(shared_smoke_path, allowed_types=(ET_EXEC, ET_DYN),
                                 label="shared-linked smoke executable")
    validate_page_policy(shared_smoke, page_size)
    shared_deps = shared_smoke.needed_libraries()
    _require(shared_needed in shared_deps,
             f"{shared_smoke.path}: shared smoke is missing DT_NEEDED {shared_needed}")
    return [
        f"PASS AArch64 ELF64 little-endian shared object: {library.path.name}",
        f"PASS public C exports: {', '.join(sorted(PUBLIC_EXPORTS))}",
        f"PASS PT_LOAD alignment/congruence: {len([p for p in library.programs if p.p_type == PT_LOAD])} segment(s), page policy {page_size}-byte",
        f"PASS static/shared smoke distinction: {static_smoke.path.name} excludes and {shared_smoke.path.name} requires DT_NEEDED {shared_needed}",
    ]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--library", required=True, help="Android AArch64 shared library ELF")
    parser.add_argument("--static-smoke", required=True, help="static-linked C API smoke executable")
    parser.add_argument("--shared-smoke", required=True, help="shared-linked C API smoke executable")
    parser.add_argument("--page-size", type=int, default=16384,
                        help="required minimum PT_LOAD alignment in bytes (default: 16384)")
    parser.add_argument("--shared-needed", default="librdr_android.so",
                        help="DT_NEEDED SONAME required by shared smoke (default: %(default)s)")
    args = parser.parse_args(argv)
    try:
        for line in validate_artifacts(args.library, args.static_smoke,
                                       args.shared_smoke, page_size=args.page_size,
                                       shared_needed=args.shared_needed):
            print(line)
    except ElfError as exc:
        print(f"FAIL Android ELF validation: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
