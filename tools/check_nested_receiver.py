"""Replay the captured 0021A980 wrapper, 002B4800 loop and its child calls."""
import json
from struct import pack, unpack

from check_joined_ee import Fixture, sparse_blob
from check_segment_box import ROOT, RETURN, bits, check, execute_words


def words(mem, addr, n):
    return [mem.read(addr+4*i,4) for i in range(n)]


def connected(invoke,mem,entry,expected,hit):
    # Supply data and dispatch slots only. No stack, cached payload or
    # precomputed local points are mapped for the native candidate.
    for table in (0x504ad8,0x507360,0x506b00):
        mem.words(table+0x58,[mem.read(table+0x58,4)])
    caller=pack("<11I",*entry["caller_result"])
    obj=entry["record"]
    def compare(status,budget=19):
        packet=pack("<9I",obj,budget,entry["caller_result"][7],*entry["world"][1:])
        blob=sparse_blob(mem)
        code,data=invoke("probe_nested",packet,caller,blob)
        want=pack("<11I",*expected) if status==1 else caller
        check(code==status and [x.raw for x in data]==[packet,want,blob],
              f"native nested {code=} {status=} got={data[1].raw.hex()} want={want.hex()}")
    compare(int(hit))
    compare(-1,18)
    last=entry["children"][-1][0]
    for addr,bad in ((last,0),(last+4,0x10000),(last+0x4c,0x7fc00000),
                     (last+0x50,0),(entry["header"][24]+19*48-4,0x7f800000),
                     (entry["source"]+0x14,0x100),(entry["nested"][0]+0x58,0x100)):
        saved=mem.read(addr,4)
        mem.words(addr,[bad])
        compare(-1)
        mem.words(addr,[saved])

    # The capture starts at the receiver. Give it a generated record-head
    # manager and permissive bounds, leaving the original EE replay untouched.
    scene=Fixture()
    scene.ram[:]=mem.ram
    scene.cells=mem.cells.copy()
    manager,heads,pool,link=0x900000,0x910000,0x920000,0x930000
    scene.words(manager+0x84,[0x5071c8])
    scene.words(manager+0xc8,[0x40004000,0x40004000,0,bits(1),0,4,heads])
    for offset in (0x2a,0x3c,0x4c,0x16):
        scene.write(manager+offset,2,128)
    scene.words(manager+0x34,[pool])
    scene.write(manager+0x24,2,1)
    scene.words(heads+20,[0xffff0000,0xffffffff,0xffffffff])
    scene.write(pool,2,65535)
    scene.words(pool+20,[link])
    scene.words(link,[obj])
    scene.words(entry["body"][1]+16,[16,32])
    scene.words(entry["holder"][3]+32,[0,0,0])
    scene.words(entry["holder"][3]+56,[bits(512)])
    sentinel=b"\xcd"*960
    for budget,bad in ((22,None),(21,None),(22,last),(22,entry["nested"][0]+0x60)):
        if bad:
            saved=scene.read(bad,4)
            scene.words(bad,[0])
        request=pack("<15I",manager,0,16,32,2,budget,*entry["world"][1:],3,0,0)+caller
        blob=sparse_blob(scene,4095)
        code,data=invoke("probe_full_scene",request,sentinel,blob)
        if bad:
            scene.words(bad,[saved])
        check(data[0].raw==request and data[2].raw==blob,"nested source modified")
        if bad or budget<22:
            check(code==-1 and data[1].raw==sentinel,"nested runtime partial output")
        else:
            out=unpack("<240I",data[1].raw)
            check(code==int(hit) and out[2:5]==(1,int(hit),0) and
                  out[192:195]==(0,19,int(hit)) and data[1].raw[724:768]==
                  (pack("<11I",*expected) if hit else caller),"nested runtime publication")
    print("PASS generated record head to captured nested receiver: 19 children, "
          "exact budget, final payload and atomic rejection")


def replay(folder, tick, invoke=None, hit=False):
    paths=[f"nested-{i}.json" for i in range(1,6)]+["paused.json"]
    frames=[]
    sp=0x1f7f600
    outer,nested=0xe55ff0,0x15b6ba0
    pcs=((0x2b4a74,0x2b4aa4,0x21a9c8,0x2bf52c,0x2bf540,0x2bf5dc) if hit else
         (0x2bf524,0x2b4800,0x292ea0,0x292ea0,0x21a9c8,0x2bf52c))
    for path,pc in zip(paths,pcs):
        stop=json.loads((ROOT/"analysis"/folder/path).read_text())
        state,f=stop["values"],stop["transformed"]
        check(state["counter"]==state["counter_end"]==tick and state["manager"]==0xdcd0b0
              and f["query_sp"]==sp and f["query_ra"]==0x31a814 and f["requested_pc"]==pc
              and f["record"]==0xe56050 and f["body"][1]==0xd5d9b0 and f["holder"][3]==outer
              and f["table"]==0x504ad8 and f["method"]==0x21a980
              and f["nested"]==[nested,0x507360,0x2b4800],"nested stop identity")
        frames.append(f)
    if hit:
        before,chosen,resume,after,published,final=frames
        entry=before
        # A separate run has the same world ray and different local pose.
        # No pose was stored there; never substitute this run's matrix.
        separate=json.loads((ROOT/"analysis/scene-c3oj5a9q/paused.json").read_text())
        standalone,=separate["query_frames"]
        check(separate["values"]["counter"]==separate["values"]["counter_end"]==3598 and
              standalone["requested_pc"]==0x2bf52c and
              all(standalone[k]==after[k] for k in ("world","query_sp","query_ra",
                  "output_ptr","caller_result")) and standalone["local"]!=after["local"] and
              standalone["world"]!=standalone["local"] and
              all((v&0x7f800000)!=0x7f800000 for v in standalone["local"][1:]),
              "independent transformed return")
    else:
        before,entry,first,last,resume,after=frames
    for f in frames[1:]:
        check(all(f[k]==before[k] for k in ("body","holder","source","mask","radius",
              "world","output_ptr")),"nested frame pairing")
        if not hit or f is not final:
            check(f["local"]==before["local"],"candidate-local segment changed")
        if not hit or f in (chosen,resume,after):
            check(f["caller_result"]==before["caller_result"] and
                  f["saved"][::2][:4]==[before["record"],0,0xdcd0b0,0x2bf52c],"saved caller")
    mem=Fixture()
    obj=before["record"]
    mem.words(obj,before["body"])
    mem.words(before["body"][1],before["holder"])
    mem.words(outer,[before["table"]])
    mem.words(outer+0x38,[before["radius"]])
    mem.words(outer+0x50,[before["source"]])
    mem.words(outer+0x5c,[nested])
    mem.words(outer+0xc40,[before["selected"]])
    mem.words(before["source"]+0x14,[before["mask"]])
    mem.words(nested,before["header"])
    # A hit capture starts after the first child accepts. Only seed fields
    # untouched by 004729D8; no predicted payload words come from the hit.
    scratch=before["result"].copy()
    if hit:
        scratch[1:10]=[0xcdcdcdcd]*9
        scratch[10]=(scratch[10]&0xffff0000)|0xcdcd
    header=entry["header"]
    check(header[20]==len(entry["poses"])==len(entry["children"])==19 and
          not header[22] and header[24]==outer+0x100 and not header[29],"nested shape layout")
    for i,(addr,method,child) in enumerate(entry["children"]):
        check(addr==0x15b7190+i*0x70 and child[0]==0x506b00 and
              mem.read(child[0]+0x58,4)==method==0x292ea0 and len(child)==21,"child dispatch")
        mem.words(header[21]+4*i,[addr])
        mem.words(addr,child)
        mem.words(header[24]+48*i,entry["poses"][i])

    if invoke:
        connected(invoke,mem,entry,frames[-1]["caller_result"],hit)
    mem.words(sp,before["world"])
    mem.words(sp+32,[before["local"][0]])
    mem.words(sp+64,scratch)
    mem.words(sp+0xa0,[before["output_ptr"]])
    mem.words(before["output_ptr"],before["caller_result"])
    r=[0]*32
    r[2],r[18],r[29],r[30]=obj,0xdcd0b0,sp,sp+4
    r[20:24]=[sp+0x40,sp+0x30,sp+0x10,sp+0x24]
    fp=[0.0]*32

    def run(pc,end,budget=256):
        trace=execute_words(mem,r,pc,(end,),clipped=True,budget=budget,registers=fp)
        check(trace[-1]==end,"unexpected stop")
        return trace

    run(0x2bf36c,0x2bf524)
    check(words(mem,sp+32,7)==before["local"] and r[2]==0x21a980 and
          r[4:7]==[outer,sp+32,sp+64],"outer dispatch")
    trace=run(0x2bf524,0x2b4800)
    check(0x21a8d0 in trace and r[4:7]==[nested,sp+32,sp+64] and
          r[29]==sp-48 and r[31]==0x21a9c8 and words(mem,nested,30)==header and
          bits(fp[12])==before["caller_result"][7],"nested preparation")
    pc=0x2b4800
    hits=[]
    for i,pose in enumerate(entry["poses"]):
        run(pc,0x292ea0)
        packet=words(mem,sp-0xe0,7)
        check(r[4:7]==[entry["children"][i][0],sp-0xe0,sp+64] and r[19]==i and
              r[29]==sp-0xe0 and r[31]==0x2b4a6c and bits(fp[12])==mem.read(sp+64+28,4)
              and packet[0]==before["local"][0],"child arguments")
        if not hit and i in (0,18):
            live=first if i==0 else last
            check(packet==live["child_segment"] and live["child_saved"][18]==0x21a9c8,
                  f"child {i} vs debugger")
        if invoke:
            args=[pack("<12I",*pose),pack("<6I",*before["local"][1:]),b"\xcd"*24]
            status,data=invoke("probe_local_segment",*args)
            check(status==1 and [v.raw for v in data]==args[:2]+[pack("<6I",*packet[1:])],
                  f"child {i} native pose")
        trace=run(0x292ea0,0x2b4a6c,1024)
        if r[2]:
            check(hit and r[2]==1 and 0x4729d8 in trace,"unexpected child acceptance")
            if not hits:
                check(packet==before["child_segment"] and words(mem,sp-0x150,6)==before["intersection"],
                      f"accepted child {i} segment or intersections")
                actual=words(mem,sp+64,11)
                check(actual==before["result"],f"child {i} result {actual=} vs {before['result']}")
            hits.append(i)
        elif not hit:
            check(0x293d70 in trace and 0x293f90 in trace and 0x293f98 not in trace and
                  0x2944a0 in trace,f"child {i} radial miss")
        pc=0x2b4a6c
    if hit:
        run(pc,0x2b4aa4)
        check(hits==[3] and hits[-1]==chosen["header"][26] and words(mem,sp+64,11)==chosen["result"],
              f"child winner {hits=}")
        pc=0x2b4aa4
    run(pc,0x21a9c8)
    check(r[2]==int(hit) and r[29]==sp-48 and words(mem,nested,30)==resume["header"] and
          words(mem,sp+64,11)==resume["result"],f"nested return {words(mem,sp+64,11)} vs {resume['result']}")
    run(0x21a9c8,0x2bf52c)
    check(r[2]==int(hit) and r[29]==sp and r[16]==obj and words(mem,outer+0xc40,1)==[after["selected"]]
          and words(mem,sp+64,11)==after["result"] and words(mem,nested,30)==after["header"]
          and words(mem,after["output_ptr"],11)==after["caller_result"],"wrapper return")
    if hit:
        run(0x2bf52c,0x2bf540)
        out=before["output_ptr"]
        check(words(mem,out,11)==published["caller_result"],"caller publication")
        # Skip remaining selectors and verify the winning pose transform separately.
        run(0x2bf580,0x2bf598)
        check(words(mem,out,11)==final["caller_result"],
              f"world result {words(mem,out,11)} vs {final['caller_result']}")
        if invoke:
            for pose,a,b in ((entry["poses"][3],chosen["result"],resume["result"]),
                             (entry["body"][4:],published["caller_result"],final["caller_result"])):
                matrix=pack("<12I",*pose)
                status,data=invoke("probe_result_transform",pack("<11I",*a),matrix)
                check(status==1 and [v.raw for v in data]==[pack("<11I",*b),matrix],"native result pose")
        summary=f"19 EE children, accepted {hits}, publication and final 44 bytes"
    else:
        summary="19 EE child misses, first/last live segments, wrapper return and scratch"
    print(f"PASS {folder} tick {tick}: {summary}"+
          ("; native candidate, 19 transforms and eight atomic errors" if invoke else ""))


def synthetic():
    """Simple capsule side hits, with real child routines and exact binary inputs."""
    mem=Fixture()
    outer,nested,source,mask,array=0x1000,0x2000,0x3000,0x4000,0x5000
    packet,result,sp=0x6000,0x7000,0x9000
    mem.words(outer,[0x504ad8])
    mem.words(outer+0x38,[bits(4)])
    mem.words(outer+0x50,[source])
    mem.words(outer+0x5c,[nested])
    mem.words(nested,[0x507360])
    mem.words(nested+0x54,[array,0])
    mem.words(packet,[0,*map(bits,(-2,0,0,2,0,0))])
    for i,x in enumerate((0.5,-0.5,0)):
        child=0xa000+256*i
        mem.words(array+i*4,[child])
        mem.words(child,[0x506b00,0x101])
        mem.words(child+0x4c,[bits(0.5),bits(1)])
        mem.words(outer+0x100+i*48,list(map(bits,(1,0,0,0,1,0,0,0,1,x,0,0))))
    for count,enabled,limit,winner,calls in (
            (0,None,2,None,0),(3,None,2,1,3),(3,0,2,None,0),(3,1,2,0,1),
            (3,5,2,2,2),(3,6,0.25,1,2),(3,7,0.125,None,3),(2,2,2,1,1)):
        mem.words(nested+0x50,[count])
        mem.words(source+0x14,[mask if enabled is not None else 0])
        if enabled is not None:
            for i in range(count):
                mem.write(mask+i,1,(enabled>>i)&1)
        mem.words(nested+0x68,[0x1234])
        mem.words(outer+0xc40,[0x5678])
        expected=[0xcdcdcdcd]*11
        mem.words(result,expected)
        r=[0]*32
        r[4:7]=[outer,packet,result]
        r[29],r[31]=sp,RETURN
        trace=execute_words(mem,r,mem.read(0x504ad8+0x58,4),clipped=True,budget=4096,f12=limit)
        check(trace.count(0x292ea0)==calls and r[2]==int(winner is not None)
              and r[29]==sp and trace.count(0x4728c0)==int(winner is not None),
              f"child count or status {count=} {enabled=} {limit=}")
        expected[7]=bits(limit)
        if winner is not None:
            x=(0,-1,-0.5)[winner]
            expected[1:9]=map(bits,(x,0,0,-1,0,0,(x+2)/4,2-x))
            expected[9:]=[0x20002,0xcdcd0001|(winner<<8)]
        actual=words(mem,result,11)
        check(actual==expected and mem.read(nested+0x68,4)==(0x1234 if winner is None else winner)
              and mem.read(outer+0xc40,4)==(0x5678 if winner is None else winner),
              f"nested publication {winner=} {actual=} {expected=}")
    print("PASS eight synthetic EE nested cases: masks, limits, replacement and result publication")


def side_cases(invoke):
    mem=Fixture()
    shape,packet,out=0x1000,0x2000,0x3000
    mem.words(shape,[0x506b00,0x101])
    sentinel=b"\xcd"*36
    total=hits=0
    for radius in (0.25,0.5,1.0):
        mem.words(shape+0x4c,[bits(radius),bits(2)])
        for z in (0,0.25*radius,-0.75*radius,2*radius):
            for y in (-0.75,0,0.625):
                for start in (-3,2):
                    for limit in (0.125,0.5,2):
                        xyz=(start,y,z,-start,y,z)
                        mem.words(packet,[0,*map(bits,xyz)])
                        r=[0]*32
                        r[4:7]=[shape,packet,out]
                        r[29],r[31]=0x9000,RETURN
                        execute_words(mem,r,0x292ea0,clipped=True,budget=1024,f12=limit)
                        expected=sentinel
                        if r[2]:
                            expected=pack("<9I",*words(mem,out+4,8),mem.read(out+40,1))
                            hits+=1
                        args=pack("<9f",*xyz,radius,2,limit)
                        code,data=invoke("probe_capsule_side",args,sentinel)
                        check(code==r[2] and [v.raw for v in data]==[args,expected],
                              f"side differential {xyz=} {radius=} {limit=}")
                        total+=1
    for xyz in ((0,-3,0,0,3,0),(-2,1.25,0,2,1.25,0),(-2,0,0.5,2,0,0.5),
                (-2,0,0,2,float("nan"),0)):
        args=pack("<9f",*xyz,0.5,2,2)
        code,data=invoke("probe_capsule_side",args,sentinel)
        check(code==-1 and [v.raw for v in data]==[args,sentinel],"unsupported capsule path")
    print(f"PASS {total} EE/native capsule cases ({hits} hits), four atomic rejections")


def run(invoke=None):
    replay("scene-ins09h_k",3802,invoke)
    replay("scene-jvad8xv6",3599,invoke,hit=True)
    synthetic()
    if invoke:
        side_cases(invoke)


if __name__=="__main__":
    run()
