"""Exercise the Android shared object via its AArch64 ABI with read-only ISO I/O."""
import os
from pathlib import Path
import struct
import sys
import zlib

sys.path.insert(0,str(Path(os.environ["TEMP"])/"opencode"/"rdr-arm-tools"))
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_INTR
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_SP, UC_ARM64_REG_LR, UC_ARM64_REG_PC

ROOT = Path(__file__).resolve().parents[1]
ISO = ROOT/"Red Dead Revolver (USA).iso"
BASE, STACK, DATA = 0x40000000, 0x50000000, 0x60000000
RETURN, READ = 0x70000000, 0x70000010


def check(ok, message):
    if not ok:
        raise ValueError(message)


def load(cpu, library="libasset-check.so"):
    with (ROOT/"analysis"/library).open("rb") as f:
        elf = ELFFile(f)
        check(elf["e_machine"]=="EM_AARCH64" and elf["e_type"]=="ET_DYN","unexpected library")
        for seg in elf.iter_segments():
            if seg["p_type"]!="PT_LOAD":
                continue
            addr, size, flags = seg["p_vaddr"], seg["p_memsz"], seg["p_flags"]
            page = addr & ~4095
            check(flags & 3 != 3 and seg["p_align"] >= 16384, "invalid load segment")
            cpu.mem_map(BASE+page,(addr-page+size+4095)&~4095,
                        ((flags&4)>>2)|(flags&2)|((flags&1)<<2))
            cpu.mem_write(BASE+addr,seg.data())
        dyn = elf.get_section_by_name(".dynsym")
        symbols = {s.name:BASE+s["st_value"] for s in dyn.iter_symbols() if s["st_value"]}
        exports = {s.name:BASE+s["st_value"] for s in dyn.iter_symbols()
                   if s["st_value"] and s["st_info"]["bind"] == "STB_GLOBAL"}
        for section in elf.iter_sections():
            if section["sh_type"]!="SHT_RELA":
                continue
            for rel in section.iter_relocations():
                check(rel["r_info_type"]==1026, "expected local AArch64 JUMP_SLOT")
                name = dyn.get_symbol(rel["r_info_sym"]).name
                cpu.mem_write(BASE+rel["r_offset"],struct.pack("<Q",symbols[name]))
    return exports


def run(iso):
    cpu = Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    symbols = load(cpu)
    cpu.mem_map(STACK,0x100000,3)
    cpu.mem_map(DATA,0x500000,3)
    cpu.mem_map(RETURN,4096,5)
    cpu.mem_write(READ,struct.pack("<II",0xd4000001,0xd65f03c0))  # svc #0; ret
    cpu.mem_write(DATA,struct.pack("<QQQ",0,ISO.stat().st_size,READ))

    def read_at(uc, interrupt, _):
        offset, dest, length = (uc.reg_read(UC_ARM64_REG_X0+i) for i in (1,2,3))
        check(interrupt==2 and uc.reg_read(UC_ARM64_REG_PC)==READ+4 and
              offset+length<=ISO.stat().st_size and length<=0x200000,"unexpected ISO call")
        iso.seek(offset)
        buf = iso.read(length)
        check(len(buf)==length,"short ISO read")
        uc.mem_write(dest,buf)
        uc.reg_write(UC_ARM64_REG_X0,1)

    cpu.hook_add(UC_HOOK_INTR,read_at)

    def call(name,*args):
        cpu.reg_write(UC_ARM64_REG_LR,RETURN)
        cpu.reg_write(UC_ARM64_REG_SP,STACK+0x100000)
        for i,value in enumerate(args):
            cpu.reg_write(UC_ARM64_REG_X0+i,value)
        cpu.emu_start(symbols[name],RETURN,timeout=10000000,count=100000000)
        check(cpu.reg_read(UC_ARM64_REG_PC)==RETURN, f"{name} exceeded budget")
        return cpu.reg_read(UC_ARM64_REG_X0)

    path, archive, row = DATA+64, DATA+256, DATA+320
    scratch, output = DATA+0x100000, DATA+0x300000
    tested = 0
    for name,lba,indices in [(b"FRONT.DAT",228304,[0,1,5,12,199,316]),
                             (b"LVLS_SNG/BARFIGHT.DAT",241555,[0,2,8,15])]:
        cpu.mem_write(path,name+b"\0")
        check(call("archive_open",DATA,path,archive)==1,"open failed")
        start = struct.unpack("<Q",cpu.mem_read(archive,8))[0]
        check(start==lba*2048,"archive offset")
        for index in indices:
            check(call("archive_entry",DATA,archive,index,row)==1,"entry failed")
            iso.seek(start+2048+16*index)
            ref = iso.read(16)
            check(cpu.mem_read(row,16)==ref,"directory row")
            _,pos,size,stored = struct.unpack("<4I",ref)
            check(0<size<=0x200000 and stored<=size,"unexpected resource size")
            check(call("archive_load",DATA,archive,index,scratch,stored,output,size-1)==0,"small output")
            check(call("archive_load",DATA,archive,index,scratch,stored,output,size)==1,"load failed")
            iso.seek(start+pos)
            expected = iso.read(stored)
            if stored!=size:
                dec = zlib.decompressobj(-15)
                expected = dec.decompress(expected,size+1)
                check(dec.eof,"reference decode")
            check(cpu.mem_read(output,size)==expected,"ARM resource mismatch")
            tested += 1
    print(f"PASS emulated Android ARM64 asset library: {tested} indexed loads matched Python")
    if "--boot" in sys.argv:
        # Exercise the entry stores on ARM64 using the independently decoded
        # local image. The full loader instruction comparison runs on Windows.
        image=(ROOT/"analysis/stage2.bin").read_bytes()
        check(len(image)==4497384,"boot image length")
        src,guest,capacity=DATA+0x500000,DATA+0xa00000,0x840000
        cpu.mem_map(src,0x500000,3)
        cpu.mem_map(guest,capacity,3)
        cpu.mem_write(src,image)
        cpu.mem_write(path,struct.pack("<QIIII",src,len(image),0x100000,0x100008,0))
        cpu.mem_write(guest,b"\xa5"*capacity)
        cpu.mem_write(archive,b"\xcd"*32)
        check(call("prepare_boot_memory",path,guest,0x7a26df,archive)==0 and
              cpu.mem_read(archive,32)==b"\xcd"*32 and cpu.mem_read(guest,capacity)==b"\xa5"*capacity,
              "ARM short boot buffer")
        expected_request=struct.pack("<8I",0x100184,60,0x551ff0,0x551ff0,
                                     0x1f60000,0x20000,0x54a000,0x1001f8)
        check(call("prepare_boot_memory",path,guest,capacity,archive)==1 and
              cpu.mem_read(archive,32)==expected_request,"ARM SetupThread arguments")
        check(call("boot_setupthread_request_valid",archive)==1,"ARM SetupThread boundary accepted")
        for index in range(8):
            original=struct.unpack_from("<I",expected_request,index*4)[0]
            cpu.mem_write(archive+index*4,struct.pack("<I",original^1))
            check(call("boot_setupthread_request_valid",archive)==0,
                  f"ARM SetupThread boundary accepted corrupted word {index}")
            cpu.mem_write(archive+index*4,struct.pack("<I",original))
        expected=bytearray(b"\xa5"*capacity)
        expected[0x100000:0x100000+len(image)]=image
        expected[0x4f6d00:0x4f6d04]=bytes(4)
        expected[0x54a000:0x7a26e0]=bytes(0x7a26e0-0x54a000)
        check(cpu.mem_read(guest,capacity)==expected and cpu.mem_read(src,len(image))==image,
              "ARM startup memory")
        print("PASS emulated ARM64 stage-2 memory, short-buffer rejection and SetupThread boundary")


if __name__ == "__main__":
    with ISO.open("rb") as stream:
        run(stream)
