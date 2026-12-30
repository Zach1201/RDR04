"""Synthetic offline regression tests for tools/check_android_elf.py."""
from __future__ import annotations

import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_android_elf as checker  # noqa: E402


EXPORTS = sorted(checker.PUBLIC_EXPORTS)
PAGE = 16384
BASE = 0x400000
DYNAMIC_OFFSET = 0x200
DYNAMIC_ADDRESS = BASE + DYNAMIC_OFFSET
DYNSTR_OFFSET = 0x300
DYNSYM_OFFSET = 0x400


def make_elf(*, elf_type: int = checker.ET_DYN, machine: int = checker.EM_AARCH64,
             elf_class: int = checker.ELFCLASS64, data_encoding: int = checker.ELFDATA2LSB,
             exports: tuple[str, ...] | None = None,
             needed: tuple[str, ...] = (), align: int = PAGE,
             vaddr: int = BASE, offset: int = 0,
             dynamic_terminator: bool = True, include_dynamic: bool = True,
             include_load: bool = True) -> bytes:
    """Build the smallest useful ELF64 image; no compiler/toolchain is involved."""
    if exports is None:
        exports = tuple(EXPORTS)
    string_table = bytearray(b"\0")
    string_offsets: dict[str, int] = {}
    for value in (*exports, *needed):
        if value not in string_offsets:
            string_offsets[value] = len(string_table)
            string_table.extend(value.encode("ascii") + b"\0")
    dynamic_items: list[tuple[int, int]] = []
    for name in needed:
        dynamic_items.append((checker.DT_NEEDED, string_offsets[name]))
    dynamic_items.extend(((checker.DT_STRTAB, BASE + DYNSTR_OFFSET),
                          (checker.DT_STRSZ, len(string_table))))
    if dynamic_terminator:
        dynamic_items.append((checker.DT_NULL, 0))
    dynamic_bytes = b"".join(struct.pack("<qQ", tag, value)
                              for tag, value in dynamic_items)

    symbols = bytearray(24)  # The required null symbol at index zero.
    for name in exports:
        symbols.extend(struct.pack("<IBBHQQ", string_offsets[name], 0x12, 0, 1,
                                   0x1000 + len(symbols), 4))

    sections_start = 0x500
    shstr = b"\0.dynstr\0.dynsym\0.dynamic\0.shstrtab\0"
    shstr_offsets = {name: shstr.index(name.encode("ascii"))
                     for name in (".dynstr", ".dynsym", ".dynamic", ".shstrtab")}
    shstr_offset = sections_start
    shoff = (shstr_offset + len(shstr) + 7) & ~7
    section_count = 5
    total_size = shoff + section_count * 64
    image = bytearray(total_size)
    image[0:16] = (b"\x7fELF" + bytes((elf_class, data_encoding, checker.EV_CURRENT,
                                        0, 0)) + bytes(7))

    # Minimal ELF64 header.
    struct.pack_into("<HHIQQQIHHHHHH", image, 16, elf_type, machine,
                     checker.EV_CURRENT, 0, 64, shoff, 0, 64, 56, 2,
                     64, section_count, 4)
    image[DYNAMIC_OFFSET:DYNAMIC_OFFSET + len(dynamic_bytes)] = dynamic_bytes
    image[DYNSTR_OFFSET:DYNSTR_OFFSET + len(string_table)] = string_table
    image[DYNSYM_OFFSET:DYNSYM_OFFSET + len(symbols)] = symbols
    image[shstr_offset:shstr_offset + len(shstr)] = shstr

    program_headers = []
    if include_load:
        program_headers.append((checker.PT_LOAD, 5, offset, vaddr, 0,
                                total_size, total_size, align))
    if include_dynamic:
        program_headers.append((checker.PT_DYNAMIC, 4, DYNAMIC_OFFSET,
                                DYNAMIC_ADDRESS, 0, len(dynamic_bytes),
                                len(dynamic_bytes), 8))
    struct.pack_into("<HHIQQQIHHHHHH", image, 16, elf_type, machine,
                     checker.EV_CURRENT, 0, 64, shoff, 0, 64, 56,
                     len(program_headers), 64, section_count, 4)
    for index, phdr in enumerate(program_headers):
        struct.pack_into("<IIQQQQQQ", image, 64 + index * 56, *phdr)

    def shdr(index: int, name: str, kind: int, addr: int, section_offset: int,
             size: int, link: int, alignment: int, entry_size: int) -> None:
        struct.pack_into("<IIQQQQIIQQ", image, shoff + index * 64,
                         shstr_offsets[name], kind, 0, addr, section_offset,
                         size, link, 0, alignment, entry_size)

    shdr(1, ".dynstr", 3, BASE + DYNSTR_OFFSET, DYNSTR_OFFSET,
         len(string_table), 0, 1, 0)
    shdr(2, ".dynsym", checker.SHT_DYNSYM, BASE + DYNSYM_OFFSET,
         DYNSYM_OFFSET, len(symbols), 1, 8, 24)
    shdr(3, ".dynamic", 6, DYNAMIC_ADDRESS, DYNAMIC_OFFSET,
         len(dynamic_bytes), 1, 8, 16)
    shdr(4, ".shstrtab", 3, 0, shstr_offset, len(shstr), 0, 1, 0)
    return bytes(image)


class AndroidElfValidatorTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.directory = Path(self.temp.name)

    def tearDown(self) -> None:
        self.temp.cleanup()

    def save(self, name: str, data: bytes) -> Path:
        path = self.directory / name
        path.write_bytes(data)
        return path

    def valid_triplet(self) -> tuple[Path, Path, Path]:
        library = self.save("librdr_android.so", make_elf())
        static_smoke = self.save("rdr_api_smoke", make_elf(
            elf_type=checker.ET_EXEC, needed=("libc.so",)))
        shared_smoke = self.save("rdr_api_shared_smoke", make_elf(
            elf_type=checker.ET_DYN, needed=("libc.so", "librdr_android.so")))
        return library, static_smoke, shared_smoke

    def test_valid_triplet_and_cli_invocation(self) -> None:
        library, static_smoke, shared_smoke = self.valid_triplet()
        lines = checker.validate_artifacts(library, static_smoke, shared_smoke)
        self.assertEqual(len(lines), 4)
        command = [sys.executable, str(ROOT / "tools" / "check_android_elf.py"),
                   "--library", str(library), "--static-smoke", str(static_smoke),
                   "--shared-smoke", str(shared_smoke)]
        result = subprocess.run(command, text=True, capture_output=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("PASS PT_LOAD alignment/congruence", result.stdout)
        self.assertIn("PASS static/shared smoke distinction", result.stdout)

    def test_rejects_truncated_and_non_elf_inputs(self) -> None:
        short = self.save("short.elf", b"\x7fELF\x02\x01")
        truncated_table = self.save("truncated-table.elf", make_elf()[:100])
        plain = self.save("plain", b"not elf" * 16)
        with self.assertRaisesRegex(checker.ElfError, "truncated ELF header"):
            checker.ElfFile.read(short)
        with self.assertRaisesRegex(checker.ElfError, "program-header table"):
            checker.ElfFile.read(truncated_table)
        with self.assertRaisesRegex(checker.ElfError, "not an ELF"):
            checker.ElfFile.read(plain)

    def test_rejects_missing_artifact(self) -> None:
        library, static_smoke, _shared_smoke = self.valid_triplet()
        with self.assertRaisesRegex(checker.ElfError, "cannot read"):
            checker.validate_artifacts(library, static_smoke,
                                       self.directory / "missing-smoke")

    def test_rejects_wrong_class_endian_machine_and_file_type(self) -> None:
        wrong_class = self.save("class32", make_elf(elf_class=1))
        wrong_endian = self.save("big-endian", make_elf(data_encoding=2))
        wrong_machine = self.save("x86_64", make_elf(machine=62))
        wrong_type = self.save("relocatable", make_elf(elf_type=1))
        with self.assertRaisesRegex(checker.ElfError, "ELFCLASS64"):
            checker.ElfFile.read(wrong_class)
        with self.assertRaisesRegex(checker.ElfError, "little-endian"):
            checker.ElfFile.read(wrong_endian)
        with self.assertRaisesRegex(checker.ElfError, "EM_AARCH64"):
            checker.validate_elf(wrong_machine, allowed_types=(checker.ET_DYN,),
                                 label="shared library")
        with self.assertRaisesRegex(checker.ElfError, "ELF type"):
            checker.validate_elf(wrong_type, allowed_types=(checker.ET_DYN,),
                                 label="shared library")

    def test_rejects_missing_public_function_export(self) -> None:
        library = self.save("missing-export.so", make_elf(exports=tuple(EXPORTS[:-1])))
        static_smoke = self.save("static", make_elf(elf_type=checker.ET_EXEC))
        shared_smoke = self.save("shared", make_elf(needed=("librdr_android.so",)))
        with self.assertRaisesRegex(checker.ElfError, "missing public C function export"):
            checker.validate_artifacts(library, static_smoke, shared_smoke)

    def test_rejects_bad_load_alignment_and_congruence(self) -> None:
        library = checker.ElfFile.read(self.save("unaligned.so", make_elf(align=4096)))
        with self.assertRaisesRegex(checker.ElfError, "p_align"):
            checker.validate_page_policy(library, PAGE)
        library = checker.ElfFile.read(self.save("incongruent.so",
                                                 make_elf(offset=0, vaddr=BASE + 4096)))
        with self.assertRaisesRegex(checker.ElfError, "not congruent"):
            checker.validate_page_policy(library, PAGE)

    def test_rejects_missing_load_segment(self) -> None:
        library = checker.ElfFile.read(self.save("no-load.so", make_elf(include_load=False)))
        with self.assertRaisesRegex(checker.ElfError, "no PT_LOAD"):
            checker.validate_page_policy(library, PAGE)

    def test_rejects_shared_smoke_missing_dt_needed(self) -> None:
        library, static_smoke, _shared_smoke = self.valid_triplet()
        shared_smoke = self.save("not-shared-linked", make_elf(needed=("libc.so",)))
        with self.assertRaisesRegex(checker.ElfError, "missing DT_NEEDED librdr_android.so"):
            checker.validate_artifacts(library, static_smoke, shared_smoke)

    def test_rejects_static_smoke_that_needs_shared_library(self) -> None:
        library, _static_smoke, shared_smoke = self.valid_triplet()
        static_smoke = self.save("wrong-static", make_elf(
            elf_type=checker.ET_EXEC, needed=("librdr_android.so",)))
        with self.assertRaisesRegex(checker.ElfError, "static smoke unexpectedly DT_NEEDEDs"):
            checker.validate_artifacts(library, static_smoke, shared_smoke)

    def test_rejects_unterminated_dynamic_segment(self) -> None:
        shared = self.save("unterminated", make_elf(dynamic_terminator=False,
                                                     needed=("librdr_android.so",)))
        elf = checker.ElfFile.read(shared)
        with self.assertRaisesRegex(checker.ElfError, "no DT_NULL terminator"):
            elf.needed_libraries()

    def test_rejects_invalid_page_policy_argument(self) -> None:
        library, static_smoke, shared_smoke = self.valid_triplet()
        with self.assertRaisesRegex(checker.ElfError, "positive power of two"):
            checker.validate_artifacts(library, static_smoke, shared_smoke, page_size=6000)


if __name__ == "__main__":
    unittest.main()
