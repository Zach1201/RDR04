"""Replay a reviewed 002ACDDC -> 002ACE20 -> 002BF540 -> 002BF580 sequence."""
import json
from struct import pack, unpack

from check_joined_ee import Fixture, sparse_blob
import check_joined_ee
from check_segment_box import ROOT, bits, check


def replay(invoke, folder, tick, duplicate_leaf):
    a,b,c,d=[json.loads((ROOT/"analysis"/folder/name).read_text())
             for name in ("first-stop.json","duplicate.json","publication.json","paused.json")]
    check({s["values"][k] for s in (a,b,c,d) for k in ("counter","counter_end")}=={tick},
          "mesh stop clock")
    f,=a["query_frames"]
    duplicate,pub,finish=[s["published"] for s in (b,c,d)]
    for stop in (duplicate,pub,finish):
        check(all(stop[k]==f[k] for k in ("query_sp","query_ra","output_ptr","world")),
              "mesh caller changed")
    check((f["query_sp"],f["candidate"],f["record"],f["last_leaf"],f["last_index"])==
          (0x1f7f600,0x10e78b0,0x14fb720,0x1146e98,2189),"accepted registers")
    check(f["local"]==duplicate["local"]==pub["local"] and f["trace"][32]==0xffffffff,
          "first accepted face")
    check(duplicate["result"][9]&65535==2189 and duplicate["trace"][32]==2189,
          "duplicate matches retained index")
    check(pub["caller_result"]==finish["caller_result"] and pub["caller_result"][0]==f["record"],
          "winner after enumeration")
    blocks=a["route"]["blocks"]
    route=a["route"]["route"]
    check(route[-2:]==[f["last_leaf"],duplicate_leaf],"duplicate route")
    mem=Fixture()
    for addr,data in blocks.items():
        mem.words(int(addr),data)
    for leaf in route[-2:]:
        table=mem.read(leaf+28,4)
        ids=[mem.read(table+26+2*i,2) for i in range(mem.read(table+24,2))]
        check(2189 in ids,"missing shared face")
    h=f["mesh"]["header"]
    check(h==blocks[str(f["candidate"])] and h[26]+12*h[19]==h[27] and
          h[27]+32*h[20]==h[28],"mesh capacities")
    packet=pack("<12I",f["candidate"],h[20],h[19],512,*f["local"][1:],
                f["caller_result"][7],mem.read(0x4f7ee0,4))
    blob=sparse_blob(mem)
    result,buf=invoke("probe_mesh_walk",packet,b"\xcd"*52,blob)
    trace=unpack("<13I",buf[1].raw)
    check(result==1 and trace[9]==2189 and trace[10]==len(route) and trace[12]>0,
          f"mesh walk {result=} {trace=}")
    request=packet+pack("<3I",f["record"],f["result"][9]>>16,(f["result"][10]>>8)&255)
    before=pack("<11I",*f["caller_result"])
    expected=pack("<11I",*finish["caller_result"])
    result,buf=invoke("probe_mesh_publish",request,before,blob)
    check(result==1 and [v.raw for v in buf]==[request,expected,blob],
          f"published {unpack('<11I',buf[1].raw)} expected {finish['caller_result']}")
    # Failure after traversal must leave all caller bytes untouched.
    for offset,word in ((12,1),(48,0),(52,65536),(56,256)):
        bad=request[:offset]+pack("<I",word)+request[offset+4:]
        result,buf=invoke("probe_mesh_publish",bad,before,blob)
        check(result==-1 and [v.raw for v in buf]==[bad,before,blob],"mesh publication failure")
    print(f"PASS {folder} tick {tick}: {trace[10]} leaves, {trace[11]} tests, "
          f"{trace[12]} duplicates; 44 live caller bytes matched before post-processing")


def synthetic_transforms(invoke, live):
    """Synthetic geometry; reuse only the reviewed dispatch and traversal bias."""
    m,heads,pool=0x900000,0xa00000,0xb00000
    objects=(0xc00100,0xc00200)
    shapes=(0xe00100,0xe00200)
    root,table,vertices=0xf00000,0xf00100,0xf00200
    faces=vertices+48
    mem=Fixture()
    dispatch=live.read(0x10e78b0,4)
    mem.words(dispatch+0x58,[live.read(dispatch+0x58,4)])
    mem.words(0x4f7ee0,[live.read(0x4f7ee0,4)])
    # Outside the one-cell grid, row 2 has a two-element list in pool +32.
    mem.words(m+0x84,[0x5071c8])
    mem.words(m+0xc8,[0,0,bits(1),bits(1),0,4,heads])
    for offset in (0x2a,0x3c,0x4c,0x16):
        mem.write(m+offset,2,128)
    mem.words(m+32,[pool])
    mem.write(m+18,2,3)
    mem.words(heads+20,[0xffffffff,0xffffffff,1])
    bounds=list(map(bits,(-8,-8,-8,8,8,8)))
    mem.words(root,bounds+[0,table])
    mem.words(table,bounds+[1 | (1<<16)])
    mem.words(vertices,list(map(bits,(-3,0,3,5,0,3,-3,0,-5))))
    mem.words(faces+32,[0,bits(1),0,0,1<<16,2,0,0])
    for i,(obj,shape) in enumerate(zip(objects,shapes)):
        holder=0xd00100+256*i
        mem.words(pool+12*(i+1),[2 if not i else 65535,0,obj])
        mem.words(obj,[0,holder,0,0])
        mem.words(holder,[0,0,0,shape,16,32,0,0])
        mem.words(shape,[dispatch])
        mem.words(shape+32,[0,0,0,0,0,0,bits(8),0])
        mem.words(shape+0x4c,[3,2])
        mem.words(shape+0x68,[vertices,faces,faces+64])
        mem.words(shape+0x7c,[root])

    start,end=(10,20,30),(14,24,32)
    sentinel=b"\xcd"*960
    packet=pack("<6I6f3I",m,0,16,32,1,9,*start,*end,3,0xabcd,0x67)+b"\xa5"*44
    # Local +Y planes face world -X and -Y respectively. Place both
    # intersections at local (1/2,0,-1/2), strictly inside the triangle.
    bases=((0,0,1,-1,0,0,0,-1,0),(1,0,0,0,-1,0,0,0,-1))
    for winner in (0,1):
        fractions=(0.25,0.75) if winner==0 else (0.75,0.25)
        expected=list(unpack("<240I",sentinel))
        # Two visits, two descents, two face tests and three enumerations.
        expected[:5]=[objects[winner],bits(0.25),2,1+winner,0]
        for i,t in enumerate(fractions):
            x,y,z=(a+t*(b-a) for a,b in zip(start,end))
            origin=(x,y-0.5,z-0.5) if i==0 else (x-0.5,y,z-0.5)
            mem.words(objects[i]+16,list(map(bits,bases[i]+origin)))

            def local(point):
                dx,dy,dz=(a-b for a,b in zip(point,origin))
                return (dz,-dx,-dy) if i==0 else (dx,-dy,-dz)

            notice=(0,i) if i<=winner else (0xffffffff,)*2
            limit=fractions[0] if i else 2
            expected[5+11*i:16+11*i]=[objects[i],shapes[i],bits(limit),
                *map(bits,local(start)+local(end)),*notice]
            expected[192+3*i:195+3*i]=[1,1,int(i<=winner)]
        normal=(-1,0,0) if winner==0 else (0,-1,0)
        expected[181:192]=[objects[winner],*map(bits,(11,21,30.5,*normal,0.25,3)),
                           0xabcd0001,0xa5a56701]
        blob=sparse_blob(mem)
        status,data=invoke("probe_full_scene",packet,sentinel,blob)
        actual=unpack("<240I",data[1].raw)
        check(status==1 and [v.raw for v in data]==[packet,pack("<240I",*expected),blob],
              f"synthetic transform {winner=} {status=} differences "
              f"{[(k,a,b) for k,(a,b) in enumerate(zip(actual,expected)) if a!=b][:12]}")
        # Exhaust the final enumeration after publication, then independently
        # corrupt the second object's rotation and translation.
        for label,address in (("budget",None),("basis",objects[1]+16),("origin",objects[1]+60)):
            request=packet
            if address is None:
                request=packet[:20]+pack("<I",8)+packet[24:]
            else:
                old=mem.read(address,4)
                mem.words(address,[0x7fc00000])
            args=[request,sentinel,sparse_blob(mem)]
            if address is not None:
                mem.words(address,[old])
            status,data=invoke("probe_full_scene",*args)
            check(status==-1 and [v.raw for v in data]==args,
                  f"synthetic transform {winner=} {label} atomic failure")
    print("PASS synthetic connected mesh: two rotated and translated winners, "
          "retention, replacement and six atomic failures")

    # Keep one synthetic empty mesh and substitute the two recorded poses.
    # The actual 0021A980 receiver must still be rejected by the mesh adapter.
    mem.write(pool+12,2,65535)
    mem.words(m+0xc8,[0x40004000,0x40004000])
    mem.words(shapes[0]+0x38,[bits(512)])
    bounds=list(map(bits,(-512,)*3+(512,)*3))
    mem.words(root,bounds+[0,table])
    mem.words(table,bounds+[0])
    for folder in ("scene-vagr4ft9","scene-euo54vu1"):
        frame=json.loads((ROOT/"analysis"/folder/"first-stop.json").read_text())["transformed"]
        mem.words(objects[0]+16,frame["body"][4:])
        query=pack("<12I",m,0,16,32,1,16,*frame["world"][1:])
        request=query+pack("<3I",3,0,0)+b"\xa5"*44
        blob=sparse_blob(mem)
        status,data=invoke("probe_full_scene",request,sentinel,blob)
        out=unpack("<240I",data[1].raw)
        check(status==0 and out[2:4]==(1,0) and out[192:195]==(1,0,0) and
              list(out[8:14])==frame["local"][1:],"connected guest pose")
        status,data=invoke("probe_bus_scene",query+pack("<I",0),sentinel[:724],blob)
        host=unpack("<181I",data[1].raw)
        check(status==0 and host[2]==1 and host[8:14]!=out[8:14],"host pose control")
        mem.words(shapes[0],[frame["table"]])
        mem.words(frame["table"]+0x58,[frame["method"]])
        args=[request,sentinel,sparse_blob(mem)]
        status,data=invoke("probe_full_scene",*args)
        check(status==-1 and [v.raw for v in data]==args,"unverified receiver accepted")
        mem.words(shapes[0],[dispatch])
    print("PASS two recorded poses with synthetic empty mesh, host controls and wrapper rejection")


def full(invoke):
    """Nine reviewed debugger stops. Use the first result scratch for opaque fields."""
    folder=ROOT/"analysis/scene-2v0qr7ex"
    stops=[json.loads((folder/name).read_text()) for name in
           [*(f"query-{i}.json" for i in range(1,9)),"paused.json"]]
    for stop in stops:
        state=stop["values"]
        check(state["counter"]==state["counter_end"]==3465 and
              state["manager"]==0xdcd0b0,"full query pairing")
    entry,returned=[s["enumeration"] for s in stops[:2]]
    frame=returned["frames"]["01F7F600"]
    expected=[o["indices"] for o in returned["outputs"]]
    check(frame["mask"]==15 and entry["stacks"]["01F7F600"]==frame["packet"] and
          len(entry["sources"])==25 and expected==[[],[],[],[154,155,164,158,159,169]],
          "full query lists")
    candidates=[s["candidate_frame"] for s in stops[2:8]]
    final=stops[-1]["published"]
    # 002BF52C s0 in call order, then 002BF5DC ra=0031A814 v0=1.
    objects=[0x14fc070,0x14fbf90,0x14fb720,0x14fbcf0,0x14fbb80,0x14fb2c0]
    check([f["record"] for f in candidates]==objects and
          [f["trace"][34] for f in candidates]==[0,0,1,0,0,0],"candidate outcomes")
    check(all(f["query_sp"]==0x1f7f600 and f["query_ra"]==0x31a814 and
              f["world"]==frame["packet"] and f["output_ptr"]==0x1f7f790
              for f in candidates+[final]),"query frame")
    check(final["caller_result"][0]==objects[2] and final["caller_result"][9]==2189,
          "live winner")
    def joined(mem,query):
        for stop in stops[2:8]:
            for addr,data in stop["route"]["blocks"].items():
                for i,word in enumerate(data):
                    address=int(addr)+4*i
                    if address in mem.cells:
                        check(mem.read(address,4)==word,"inconsistent sparse input")
                    mem.write(address,4,word)
        first=candidates[0]
        packet=pack("<26I",*query,3,first["result"][9]>>16,(first["result"][10]>>8)&255,
                    *first["caller_result"])
        blob=sparse_blob(mem,4095)
        sentinel=b"\xcd"*960
        status,data=invoke("probe_full_scene",packet,sentinel,blob)
        check(status==1 and data[0].raw==packet and data[2].raw==blob,
              f"full query status {status}")
        out=unpack("<240I",data[1].raw)
        check(out[:4]==(objects[2],final["caller_result"][7],6,1),"scene outcome")
        for i,f in enumerate(candidates):
            notice=(0,i) if i==2 else (0xffffffff,0xffffffff)
            row=(f["record"],f["candidate"],f["caller_result"][7],*f["local"][1:],*notice)
            check(out[5+11*i:16+11*i]==row,f"live candidate {i}")
            if i:
                delta=tuple(f["counters"][k]-candidates[i-1]["counters"][k] for k in (1,2,3))
                counts=out[192+3*i:195+3*i]
                check(counts==delta,f"candidate {i} {counts=} {delta=}")
        check(list(out[181:192])==final["caller_result"],f"full query payload {out[181:192]}")
        synthetic_transforms(invoke,mem)
        # Damage the last receiver only after the earlier candidates have published.
        receiver=out[5+11*(len(candidates)-1)+1]
        vbase=mem.read(receiver+0x68,4)
        fbase=mem.read(receiver+0x6c,4)
        extent=mem.read(receiver+0x70,4)
        # The table is shared. Redirect only this receiver to an invalid slot.
        faults=(("vertex extent",receiver+0x68,vbase+16),
                ("face extent",receiver+0x6c,fbase+4),
                ("extent end",receiver+0x70,extent+4),
                ("dispatch",receiver,receiver+0x68-0x58),
                ("vertex count",receiver+0x4c,mem.read(receiver+0x4c,4)+1),
                ("face count",receiver+0x50,mem.read(receiver+0x50,4)+1))
        for label,address,value in faults:
            old=mem.read(address,4)
            try:
                mem.words(address,[value])
                broken=sparse_blob(mem,4095)
                status,data=invoke("probe_full_scene",packet,sentinel,broken)
                check(status==-1 and [v.raw for v in data]==[packet,sentinel,broken],
                      f"late receiver {label} failure")
            finally:
                mem.words(address,[old])
            check(mem.read(address,4)==old and sparse_blob(mem,4095)==blob,
                  f"restore receiver {label}")
        # Remove the last receiver root after a previous candidate has won.
        mem.cells.remove(candidates[-1]["root"])
        broken=sparse_blob(mem,4095)
        status,data=invoke("probe_full_scene",packet,sentinel,broken)
        check(status==-1 and [v.raw for v in data]==[packet,sentinel,broken],"late scene failure")
    check_joined_ee.replay(invoke,entry,0xdcd0b0,frame,0,0xc10f,0xffffffff,expected,
                           full_query=joined)
    print("PASS scene-2v0qr7ex: 25 sources, six mesh calls, face 2189, final 44 bytes; "
          "six late receiver corruptions and missing-root failure")
