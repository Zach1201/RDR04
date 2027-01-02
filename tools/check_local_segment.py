"""Replay 002BF36C..002BF520 up to the indirect receiver call."""
import json
import random
from struct import pack

from check_segment_box import ROOT, Memory, bits, check, execute_words


def run(invoke):
    mem=Memory((ROOT/"analysis/stage2.bin").read_bytes())
    sp,obj,holder,receiver,out=0x1000,0x2000,0x3000,0x4000,0x5000
    table=0x504ad8
    mem.write(obj+4,4,holder)
    mem.write(holder+12,4,receiver)
    mem.write(receiver,4,table)
    mem.write(sp+0xa0,4,out)
    mem.write(out+0x1c,4,bits(2))
    sentinel=b"\xcd"*24

    def compare(pose,world,expected=None):
        for i,x in enumerate(pose):
            mem.write(obj+16+4*i,4,x)
        for i,x in enumerate(world):
            mem.write(sp+4+4*i,4,x)
        mem.ram[sp+0x24:sp+0x3c]=sentinel
        r=[0]*32
        r[2],r[29],r[30]=obj,sp,sp+4
        r[20:24]=[sp+0x40,sp+0x30,sp+0x10,sp+0x24]
        execute_words(mem,r,0x2bf36c,(0x2bf524,),clipped=True,budget=128)
        check(r[2]==0x21a980 and r[4:7]==[receiver,sp+32,sp+64],"local dispatch")
        local=bytes(mem.ram[sp+0x24:sp+0x3c])
        if expected is not None:
            check(local==pack("<6I",*expected),"EE vs live local segment")
        a,b=pack("<12I",*pose),pack("<6I",*world)
        status,data=invoke("probe_local_segment",a,b,sentinel)
        check(status==1 and [v.raw for v in data]==[a,b,local],"native local segment")

    for folder,tick in (("scene-vagr4ft9",3546),("scene-euo54vu1",3797)):
        pair=[]
        for filename,pc in (("first-stop.json",0x2bf524),("paused.json",0x2bf52c)):
            stop=json.loads((ROOT/"analysis"/folder/filename).read_text())
            state,f=stop["values"],stop["transformed"]
            check(state["counter"]==state["counter_end"]==tick and
                  state["manager"]==0xdcd0b0 and f["query_sp"]==0x1f7f600 and
                  f["query_ra"]==0x31a814 and f["requested_pc"]==pc and
                  f["record"]==0xe56050 and f["body"][1]==0xd5d9b0 and
                  f["holder"][3]==0xe55ff0 and f["output_ptr"]==0x1f7f790 and
                  f["table"]==table and f["method"]==0x21a980,"transformed candidate")
            pair.append(f)
            if tick==3797:
                check(f["nested"]==[0x15b6ba0,0x507360,0x2b4800] and
                      mem.read(0x507360+0x58,4)==0x2b4800,"nested receiver table")
        before,after=pair
        check(all(before[k]==after[k] for k in ("body","holder","world","local","caller_result")) and
              before["world"][1:]!=before["local"][1:],"transform pairing")
        pose=before["body"][4:]
        world=before["world"][1:]
        compare(pose,world,before["local"][1:])
        print(f"PASS {folder} tick {tick}: all six live local coordinates, receiver 0021A980")
    for index in (0,8,11,12,17):
        bad=pose.copy()
        xyz=world.copy()
        if index<12:
            bad[index]=0x7fc00000
        else:
            xyz[index-12]=0x7f800000
        args=[pack("<12I",*bad),pack("<6I",*xyz),sentinel]
        status,data=invoke("probe_local_segment",*args)
        check(status==-1 and [v.raw for v in data]==args,"partial local output")
    rng=random.Random(0x2bf36c)
    for _ in range(256):
        compare([bits(rng.uniform(-2,2)) for _ in range(12)],
                [bits(rng.uniform(-300,300)) for _ in range(6)])
    print("PASS 256 modeled EE local transforms and five atomic rejections on supplied targets")
