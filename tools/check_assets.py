"""Compare the C reader to an independent ISO walk and Python raw DEFLATE.
Only metadata and aggregate counts are reported. No extracted resource files.
"""
import ctypes as c
from pathlib import Path
import random
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
ISO = ROOT / "Red Dead Revolver (USA).iso"
U32, U64, PTR = c.c_uint32, c.c_uint64, c.c_void_p
Read = c.CFUNCTYPE(c.c_int, PTR, U64, PTR, U32)


class Disc(c.Structure):
    _fields_ = [("state", PTR), ("size", U64), ("read", Read)]


class Extent(c.Structure):
    _fields_ = [("start", U64), ("size", U32)]


class Archive(c.Structure):
    _fields_ = [("file", Extent), ("count", U32), ("directory", U32), ("names", U32)]


class Asset(c.Structure):
    _fields_ = [("name", U32), ("offset", U32), ("size", U32), ("stored", U32)]


lib = c.CDLL(str(ROOT / "analysis" / "asset-test.dll"))
lib.iso_find.argtypes = [c.POINTER(Disc), c.c_char_p, c.POINTER(Extent)]
lib.archive_open.argtypes = [c.POINTER(Disc), c.c_char_p, c.POINTER(Archive)]
lib.archive_entry.argtypes = [c.POINTER(Disc), c.POINTER(Archive), U32, c.POINTER(Asset)]
lib.archive_load.argtypes = [c.POINTER(Disc), c.POINTER(Archive), U32, PTR, U32, PTR, U32]
lib.inflate_raw.argtypes = [PTR, U32, PTR, U32]


def check(ok, message):
    if not ok:
        raise ValueError(message)


def walk(read, record, prefix=b"", depth=0):
    check(depth < 8, "too many nested directories")
    offset = int.from_bytes(record[2:6], "little")*2048
    size = int.from_bytes(record[10:14], "little")
    check(size <= 16*1024*1024, "directory too large")
    data = read(offset, size)
    i = 0
    while i < len(data):
        length = data[i]
        if not length:
            i = (i//2048+1)*2048
            continue
        rec = data[i:i+length]
        i += length
        name = rec[33:33+rec[32]].split(b";", 1)[0]
        if name in (b"\0", b"\1"):
            continue
        if rec[25] & 2:
            yield from walk(read, rec, prefix+name+b"/", depth+1)
        else:
            yield prefix+name, 2048*int.from_bytes(rec[2:6], "little"), int.from_bytes(rec[10:14], "little")


def check_streams():
    rng = random.Random(37)
    for level, strategy in [(0,0), (6,zlib.Z_FIXED), (9,0)]:
        for raw in [b"", b"A"*131072, rng.randbytes(2049)*33, bytes(range(255))*257]:
            enc = zlib.compressobj(level,zlib.DEFLATED,-15,8,strategy)
            data = enc.compress(raw)+enc.flush()
            buf = c.create_string_buffer(len(raw)+1)
            check(lib.inflate_raw(data,len(data),buf,len(raw)) and buf.raw[:-1]==raw, "raw inflate")
            for bad in [data[:-1], data+b"\0", b"\x07", b"\x01\xff\xff\x00\x00"]:
                check(not lib.inflate_raw(bad,len(bad),buf,len(raw)), "invalid stream accepted")
            check(not lib.inflate_raw(data,len(data),buf,len(raw)+1), "output size mismatch accepted")
    print("PASS stored, fixed and dynamic DEFLATE, multi-block input and malformed streams")


def scan(f):
    size = ISO.stat().st_size
    def read(offset, length):
        f.seek(offset)
        data = f.read(length)
        check(len(data)==length, "truncated ISO")
        return data

    @Read
    def callback(_, offset, dest, length):
        if offset+length>size:
            return 0
        f.seek(offset)
        data = f.read(length)
        if len(data)!=length:
            return 0
        c.memmove(dest, data, length)
        return 1

    disc = Disc(None,size,callback)
    root = read(16*2048+156,34)
    files = list(walk(read,root))
    archives = entries = packed = decoded = textures = 0
    for path, offset, length in files:
        extent = Extent()
        check(lib.iso_find(disc,path.lower(),extent) and (extent.start,extent.size)==(offset,length),
              f"ISO mismatch {path!r}")
        if not path.endswith(b".DAT"):
            continue
        archive = Archive()
        check(lib.archive_open(disc,path,archive), f"archive header {path!r}")
        magic,count,table,names = struct.unpack("<4sIII",read(offset,16))
        check(magic in (b"Dave",b"DAVE") and (archive.count,archive.directory,archive.names)==
              (count,table,names), "archive header mismatch")
        archives += 1
        check(table<=16*1024*1024, "directory too large")
        directory = read(offset+2048,table)
        entry = Asset()
        check(not lib.archive_entry(disc,archive,count,entry), "out-of-range entry accepted")
        for i in range(count):
            check(lib.archive_entry(disc,archive,i,entry), f"invalid row {path!r}:{i}")
            row = struct.unpack_from("<4I",directory,i*16)
            check(row==(entry.name,entry.offset,entry.size,entry.stored), "entry mismatch")
            entries += 1
            compressed = entry.size!=entry.stored
            packed += compressed
            # Only inspect frontend resources and a sample from the initial level.
            if path!=b"FRONT.DAT" and not (path==b"LVLS_SNG/BARFIGHT.DAT" and i<16):
                continue
            check(0<entry.size<=16*1024*1024, "sample exceeds memory limit")
            scratch = c.create_string_buffer(entry.stored)
            output = c.create_string_buffer(entry.size)
            if compressed:
                check(not lib.archive_load(disc,archive,i,scratch,entry.stored-1,output,entry.size),
                      "insufficient scratch accepted")
            check(not lib.archive_load(disc,archive,i,scratch,entry.stored,output,entry.size-1),
                  "insufficient destination accepted")
            check(lib.archive_load(disc,archive,i,scratch,entry.stored,output,entry.size),
                  f"load failed {path!r}:{i}")
            data = read(offset+entry.offset,entry.stored)
            if compressed:
                ref = zlib.decompressobj(-15)
                data = ref.decompress(data,entry.size+1)
                check(ref.eof and not ref.unused_data and not ref.unconsumed_tail, "invalid reference stream")
            check(output.raw==data, "resource bytes differ")
            decoded += 1
            if len(data)>=14:
                w,h,kind = struct.unpack_from("<3H",data)
                depth = {14:8,16:4}.get(kind)
                if depth and w and h and len(data)==14+4*(1<<depth)+w*h*depth//8:
                    textures += 1
    for bad in [b"", b"/FRONT.DAT", b"../FRONT.DAT", b"LVLS_SNG", b"FRONT.DAT/X", b"missing"]:
        check(not lib.iso_find(disc,bad,Extent()), "invalid path accepted")
    check(not lib.archive_open(disc,b"SYSTEM.CNF",Archive()), "non-archive accepted")
    check(not lib.iso_find(Disc(None,17*2048,callback),b"FRONT.DAT",Extent()), "short image accepted")
    check((len(files),archives,entries,packed,decoded)==(103,66,127365,117791,333),"unexpected disc layout")
    print(f"PASS {len(files)} ISO files, {archives} DAT archives, {entries} rows, {packed} packed")
    print(f"PASS {decoded} in-memory resource comparisons; {textures} match candidate indexed texture sizes")


if __name__ == "__main__":
    check_streams()
    with ISO.open("rb") as stream:
        scan(stream)
