"""Replay driver. The local image stays in memory; no game data in the ELF."""
import hashlib
import argparse
import secrets
import os
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "analysis"
sys.path.insert(0, str(Path(os.environ["TEMP"]) / "opencode" / "rdr-arm-tools"))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def parse_elf(elf):
    require(elf[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<HH", elf, 16) == (3, 183),
            "expected AArch64 little-endian PIE")
    entry, off = struct.unpack_from("<QQ", elf, 24)
    stride, count = struct.unpack_from("<HH", elf, 54)
    segments = []
    for i in range(count):
        kind, flags, pos, addr, _, size, total, align = struct.unpack_from("<II6Q", elf, off+i*stride)
        require(kind != 3, "unexpected runtime interpreter")
        if kind == 1:
            require(align >= 16384 and (pos-addr) % 16384 == 0 and size <= total
                    and flags & 3 != 3 and pos+size <= len(elf), "invalid load segment")
            segments.append((addr, elf[pos:pos+size], total, flags))
        if kind == 2:
            for tag, value in struct.iter_unpack("<QQ", elf[pos:pos+size]):
                require(tag != 1 and not (tag in (2, 8, 18, 35) and value),
                        "unexpected library or relocation requirement")
    require(any(a <= entry < a+len(data) and flags & 1 for a,data,_,flags in segments),
            "entry is outside code")
    print("PASS freestanding AArch64 PIE, 16 KiB aligned, no loader or relocations")
    return entry, segments


def emulate(program, stream):
    from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_INTR
    from unicorn.arm64_const import (UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X1,
                                     UC_ARM64_REG_X2, UC_ARM64_REG_X8)
    entry, segments = program
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    base = 0x40000000
    for addr, data, size, flags in segments:
        page = addr & ~4095
        protection = ((flags & 4) >> 2) | (flags & 2) | ((flags & 1) << 2)
        cpu.mem_map(base+page, (addr-page+size+4095) & ~4095, protection)
        if data:
            cpu.mem_write(base+addr, data)
    cpu.mem_map(0x70000000, 0x100000)
    cpu.reg_write(UC_ARM64_REG_SP, 0x70100000)
    result = bytearray()
    consumed = 0
    status = None

    def syscall(uc, interrupt, _):
        nonlocal consumed, status
        fd, ptr, size, call = (uc.reg_read(reg) for reg in
                              (UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X2, UC_ARM64_REG_X8))
        require(interrupt == 2, f"unexpected ARM interrupt {interrupt}")
        if call == 93:
            status = fd
            uc.emu_stop()
            return
        if call == 63 and fd == 0:
            chunk = stream[consumed:consumed+min(size, 65521)]
            if chunk:
                uc.mem_write(ptr, chunk)
            consumed += len(chunk)
            size = len(chunk)
        elif call == 64 and fd == 1:
            size = min(size, 4093)
            result.extend(uc.mem_read(ptr, size))
        else:
            raise ValueError(f"unexpected system call {call}")
        uc.reg_write(UC_ARM64_REG_X0, size)

    cpu.hook_add(UC_HOOK_INTR, syscall)
    cpu.emu_start(base+entry, 0, timeout=60000000, count=250000000)
    require(status == 0 and consumed == len(stream), f"ARM status {status}, read {consumed}")
    return result


def replay(image, count, frames):
    data = bytearray(struct.pack("<4sII", b"RDR1", count, frames))
    data.extend(image)
    for i in range(frames):
        size = (4,8,20,0)[i%4]
        packet = bytes((0,(0x41,0x73,0x79,0)[i%4],254-i%3,191)) + bytes(range(4,20))
        impulse = 2 if not i else -4 if i == 320 else 0
        data.extend(struct.pack("<4fI20s", 1/64, impulse,0,0,size,packet))
    return data


def host(data, expected=0):
    run = subprocess.run([OUT/"replay.exe"], input=data, capture_output=True, timeout=30)
    require(run.returncode == expected, f"host exit {run.returncode}, expected {expected}")
    return run.stdout


def device(serial, data):
    """Opt-in only: stream replay data to the selected device, remove test binary."""
    remote = "/data/local/tmp/rdr-replay-" + secrets.token_hex(8)
    def adb(*args, stream=None):
        return subprocess.run(["adb","-s",serial,*args],input=stream,stdout=subprocess.PIPE,
                              check=True,timeout=90).stdout
    require(adb("get-state").strip()==b"device","device is offline or unauthorized")
    require(b"arm64-v8a" in adb("shell","getprop","ro.product.cpu.abilist"),"need an ARM64 device")
    try:
        adb("push",str(OUT/"replay-arm64"),remote)
        adb("shell","chmod","700",remote)
        return adb("shell","-T",remote,stream=data)
    finally:
        adb("shell","rm","-f",remote)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host-only",action="store_true",help="skip Unicorn")
    parser.add_argument("--device",help="also run on this explicitly selected adb device")
    args = parser.parse_args()
    image = (OUT/"stage2.bin").read_bytes()
    require(hashlib.sha256(image).hexdigest() ==
            "d1756feca6c1c4574afc28b40a718ef68963c40a8b2ad019e880bc8f4abcfc91", "image mismatch")
    program = parse_elf((OUT/"replay-arm64").read_bytes())
    frames, count = 640, 3
    data = replay(image,count,frames)
    result = host(data)
    require(len(result)>64*frames and result == host(data), "nondeterministic or truncated replay")
    previous = 0
    for i in range(frames):
        tick,calls,visits,moves,mask,history,x,y,z,counter,seed,dt = struct.unpack_from(
            "<6I3f2If",result,i*64)
        queries,cx,cy,cz = struct.unpack_from("<I3f",result,i*64+48)
        expected = 0 if i%4 == 3 else 0x140+0x100*(i%3)
        require(tick == i+1 and calls == tick*(count+2) and visits >= tick*count and dt == 1/64,
                f"schedule at {i}")
        require(queries == 2*tick and cx==1 and cz==0 and
                abs(cy+9.8*tick*(tick+1)/(2*64*64)) < 0.003, f"motion array at {i}")
        require(mask == expected and history == (previous if expected else 0), f"pad at {i}")
        previous = expected
        require(x == 2+min(tick,640-tick)/32 and y == 0 and z == 3, f"pose at {i}")
        require((seed == 1) == (tick <= 512) and counter <= 512, f"maintenance at {i}")
    require(moves == 2 and visits == count*frames+1, "grid crossing and revisit")
    host(data[:100],2)
    host(data[:-1],4)
    host(replay(image,65,1),3)
    host(replay(image,64,2))
    bad = replay(image,1,1)
    bad[-24:-20] = struct.pack("<I",3)
    host(bad,5)
    bad = replay(image,1,1)
    bad[12+0x407514:12+0x407518] = bytes(4)
    host(bad,5)
    print(f"PASS Windows {frames} frames, {calls} body updates, {visits} record visits, {moves} moves")
    print("PASS deterministic replay, capacity, short input, invalid pad and invalid dispatch")
    if not args.host_only:
        actual = emulate(program,bytes(data))
        require(actual == result, "ARM output differs from Windows")
        print(f"PASS emulated ARM64 matched all {len(result)} output bytes including final arena")
    if args.device:
        require(device(args.device,data)==result,"Android replay differs from Windows")
        print(f"PASS physical or virtual Android device {args.device}: {len(result)} bytes")


if __name__ == "__main__":
    main()
