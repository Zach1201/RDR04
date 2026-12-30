"""Replay decoded input rows through local EE calls without cached predicate decisions."""
from struct import pack

from check_broadphase_loop import PAIRS, TABLE
from check_segment_box import ROOT, RETURN, Memory, bits, check, execute_words, value
import check_scene_query as scene


class Fixture(Memory):
    def __init__(self):
        image = (ROOT/"analysis/stage2.bin").read_bytes()
        super().__init__(image)
        self.ram.extend(bytes(0x2000000-len(self.ram)))
        self.cells = set()
        self.image_end = 0x100000+len(image)

    def write(self, address, width, data):
        super().write(address,width,data)
        self.cells.update(range(address,address+width))

    def read(self, address, width):
        if not (0x100000 <= address <= self.image_end-width):
            check(all(i in self.cells for i in range(address,address+width)),
                  f"unmapped EE read {address:08x}/{width}")
        return super().read(address,width)

    def words(self, base, words):
        for i,word in enumerate(words):
            self.write(base+4*i,4,word)


def sparse_blob(mem,capacity=2047):
    addresses = sorted({a&~3 for a in mem.cells})
    check(len(addresses)<=capacity, f"snapshot capacity: {len(addresses)}")
    return pack("<I",len(addresses))+b"".join(
        pack("<III",a,Memory.read(mem,a,4),sum(1<<j for j in range(4) if a+j in mem.cells))
        for a in addresses)


def bus_case(invoke, mem, query, expected):
    blob = sparse_blob(mem)
    packet = pack("<12I",*query)
    sentinel = [0xdead]*517
    status,data = invoke("probe_bus_lists",packet,pack("<517H",*sentinel),blob)
    result = -1
    if expected is not None:
        sentinel[:4] = list(map(len,expected))
        sentinel[516] = sum(sentinel[:4])
        result = int(bool(sentinel[516]))
        for c,indices in enumerate(expected):
            start = 4+128*c
            sentinel[start:start+len(indices)] = indices
    check(status == result and data[1].raw == pack("<517H",*sentinel) and
          data[2].raw == blob and data[0].raw == packet, f"guest bus comparison {status=} {result=}")
    if expected is None:
        scene_error(invoke,query,blob)
    return blob


def scene_error(invoke,query,blob):
    sentinel = b"\xcd"*724
    packet = pack("<13I",*query,1)
    status,data = invoke("probe_bus_scene",packet,sentinel,blob)
    check(status == -1 and [b.raw for b in data] == [packet,sentinel,blob], "partial scene output")


def scene_cases(invoke,query,blob,e,channels,visits,split_blob=None):
    """Feed EE consumer results to the independent 002BF168 interpreter.
    Its small address space requires remapping object and receiver addresses.
    Native code must discover the same order from the original sparse inputs.
    """
    count = sum(map(len,channels))
    check(count <= 16, "trace capacity")
    cases=[(0,blob,0),(1,blob,0)]
    if split_blob:
        cases.extend([(2,blob,2),(2,split_blob,6)])
    for mode,snapshot,cost in cases:
        sc = scene.Scenario()
        sc.mem.write(scene.MANAGER+0x84,4,scene.TABLE)
        sc.broadphase = int(count>0)
        sc.list_mask = [1,2,4,8]
        sc.count = list(map(len,channels))
        ordered,original = [],{0:0}
        for sel,objects in enumerate(channels):
            for j,obj in enumerate(objects):
                mapped = 0x4000+256*len(ordered)
                original[mapped]=obj
                sc.object[sel][j]=mapped
                row=e["objects"][str(obj)]
                sc.mem.write(mapped+4,4,mapped+64)
                sc.mem.write(mapped+76,4,mapped+128)
                for k,word in enumerate(row["body"][4:]):
                    sc.mem.write(mapped+16+4*k,4,word)
                ordered.append((obj,row["header"][3],sel,j))
        sc.steps = [(bool(mode),bits(0.5 if mode==2 else t))
                    for t in ([0.75,0.25]+[0.5]*count)[:count]]
        xyz = list(map(value,query[6:]))
        status,who,limit,calls,notices = scene.run(sc,xyz[:3],xyz[3:],query[4])
        check(calls==count and len(sc.frames)==count, "EE narrow call count")
        words=[original[who],limit,calls,notices,query[5]-visits-count-1-cost*count]
        for (obj,receiver,sel,j),bound,frame in zip(ordered,sc.narrow,sc.frames):
            notice=(sel,j) if (sel,j) in sc.notify else (0xffffffff,)*2
            words.extend((obj,receiver,bound,*frame,*notice))
        expected = pack(f"<{len(words)}I",*words).ljust(724,b"\xcd")
        packet = pack("<13I",*query,mode)
        result,data = invoke("probe_bus_scene",packet,b"\xcd"*724,snapshot)
        check(result==status and [b.raw for b in data]==[packet,expected,snapshot],
              f"joined scene mismatch {mode=} {cost=} {count=} {result=} {status=}")
    # A final enumeration call is needed even after a successful publication.
    scene_error(invoke,query[:5]+[visits+count]+query[6:],blob)


def replay(invoke, e, manager, frame, excluded, mask1, mask2, expected, *, faults=False,
           full_query=None):
    mem = Fixture()
    sp = 0x1f70000
    def call(pc, *args):
        r = [0]*32
        r[4:4+len(args)] = args
        r[29],r[31] = sp,RETURN
        trace = execute_words(mem,r,pc,budget=50000)
        check(r[29] == sp, "joined EE stack")
        return r[2],trace

    mem.words(manager+0x84,[TABLE])
    mem.words(manager+0xe0,[e["heads"]])
    mem.write(manager+0xdc,2,e["size"])
    mem.words(sp,frame["packet"])
    for (count,ptr),out in zip(PAIRS,e["outputs"]):
        mem.write(manager+count-2,2,out["cap"])
        mem.write(manager+count,2,99)
        mem.words(manager+ptr,[out["base"]])
        mem.write(out["base"]+2*out["cap"],2,0xa55a)
    for field,pool in e["pools"].items():
        mem.words(manager+int(field),[pool["base"]])
        mem.write(manager+{52:36,68:56,84:72,32:18}[int(field)],2,pool["capacity"])
    for group in e["groups"]:
        for j,index in enumerate(group["entries"]):
            mem.write(e["heads"]+10*group["row"]+2*j,2,index)
    for key,src in e["sources"].items():
        addr,obj = src["addr"],src["obj"]
        mem.write(addr,2,src["next"])
        if key.startswith("52:"):
            # The recorder dereferenced the intermediate link without saving its address.
            link = src.get("link",0x80000+4*int(key.split(":")[1]))
            mem.words(addr+20,[link])
            mem.words(link,[obj])
        else:
            mem.words(addr+8,[obj])
    for obj,data in e["objects"].items():
        mem.words(int(obj),data["body"])
        mem.words(data["body"][1],data["header"])
        if data["local"] is not None:
            mem.words(data["header"][3]+32,data["local"])
        if e.get("synthetic_mesh"):
            shape = data["header"][3]
            root,table,faces,vertices = 0xf00000,0xf00100,0xf00200,0xf00300
            mem.words(shape+0x68,[vertices,faces])
            mem.words(shape+0x7c,[root])
            bounds = [bits(x) for x in (-2,-2,-2,2,2,2)]
            mem.words(root,bounds+[0,table])
            mem.words(table,bounds+[1])
            mem.words(faces,[0,bits(1),0,0,1<<16,2,0,0])
            mem.words(vertices,[bits(x) for x in (-1,0,1,2,0,1,-1,0,-2)])
    if "grid" in e:
        mem.words(manager+0xc8,e["grid"])
        query = [manager,excluded,mask1,mask2,frame["mask"],512,*frame["packet"][1:]]
        blob = bus_case(invoke,mem,query,expected)
        if full_query:
            full_query(mem,query)
        split_blob=None
        if e.get("synthetic_mesh"):
            # Local segment (0,1,0) -> (0,-1,0). A split at Y=.5
            # retains the first face until its duplicate in the lower leaf.
            children=0xf00400
            mem.words(root,[bits(x) for x in (-2,-1,-2,2,2,2)]+[children,0])
            for idx,lo,hi in ((2,0.5,2),(0,-1,0.5)):
                mem.words(children+32*idx,[bits(x) for x in (-2,lo,-2,0,hi,0)]+[0,table])
            split_blob=sparse_blob(mem)
        if faults:
            bus_case(invoke,mem,query[:5]+[4]+query[6:],None)
            last = e["sources"]["32:5"]["addr"]
            for addr,width,v in ((manager+0xdc,2,2),(manager+0xe0,4,0x1fffffe),
                                 (manager+0x12,2,5),(manager+0x16,2,0),
                                 (manager+0x20,4,0x1fffffc),(last,2,6),
                                 (last,2,5),(last+8,4,0x1fffff0),(0x80004,4,0)):
                old = mem.read(addr,width)
                mem.write(addr,width,v)
                bus_case(invoke,mem,query,None)
                mem.write(addr,width,old)
            mem.cells.remove(last+8)
            bus_case(invoke,mem,query,None)
            mem.cells.add(last+8)
        call(0x2c0330,manager,sp+4,sp+16)
        n = mem.read(0x79f894,2)
        check(n == len(e["groups"]) and
              [mem.read(0x79f898+4*i,4) for i in range(n)] == [g["row"] for g in e["groups"]],
              "joined EE grid")
    else:
        mem.write(0x79f894,2,len(e["groups"]))
        mem.words(0x79f898,[g["row"] for g in e["groups"]])
    call(0x2b82d8,manager)
    status,trace = call(0x2bd528,manager,sp+4,sp+16,excluded,mask1,mask2,frame["mask"])
    total = sum(map(len,expected))
    check(status == mem.read(manager+16,1) == int(total != 0) and
          mem.read(manager+6,2) == total, "joined EE totals")
    for c,((count,ptr),out) in enumerate(zip(PAIRS,e["outputs"])):
        base,n = mem.read(manager+ptr,4),mem.read(manager+count,2)
        check(n == len(expected[c]) and [mem.read(base+2*i,2) for i in range(n)] == expected[c]
              and mem.read(base+2*out["cap"],2) == 0xa55a, "joined EE list")
    channels=[[] for _ in range(4)]
    for selector,channel in enumerate((3,0,1,2)):
        check(call(0x2b8118,manager,selector)[0] == 1<<selector, "EE selector")
        check(call(0x2b80b0,manager,selector)[0] == len(expected[channel]), "EE count")
        for j,index in enumerate(expected[channel]):
            key = f"{(52,68,84,32)[channel]}:{index}"
            obj=call(0x2b8180,manager,j,selector)[0]
            check(obj == e["sources"][key]["obj"], "EE consumer")
            channels[selector].append(obj)
    if "grid" in e:
        scene_cases(invoke,query,blob,e,channels,trace.count(0x2bca40),split_blob)
    return trace.count(0x2bca40),trace.count(0x2842f0)


def synthetic(invoke):
    # Outside the one-cell grid: only row 2. Distinct transformed objects
    # exercise both record heads and the three short-stride source pools.
    e = dict(size=4,heads=0xa00000,synthetic_mesh=True,groups=[dict(row=2,entries=[1,2,3,4,5])],
             grid=[0,0,bits(1),bits(1),0], sources={}, objects={}, pools={},
             outputs=[dict(base=0xa01000+512*i,cap=128) for i in range(4)])
    for channel,(field,cap) in enumerate(((52,5),(68,3),(84,4),(32,6))):
        stride = 704 if not channel else 12
        base = 0xb00000+channel*0x10000
        e["pools"][str(field)] = dict(base=base,capacity=cap,stride=stride)
        for i in ((1,4) if not channel else (cap-1,)):
            obj,holder,shape = 0xc00000+i*256,0xd00000+i*256,0xe00000+i*256
            e["sources"][f"{field}:{i}"] = dict(addr=base+stride*i,obj=obj,next=65535)
            body = [0,holder,0,0]+list(map(bits,(0,1,0,-1,0,0,0,0,1,0,0,2)))
            local = list(map(bits,(2 if i==4 else 0,0,0,0,0,0,1,0)))
            e["objects"][str(obj)] = dict(body=body,header=[0,0,0,shape,16,32,0,0],local=local)
    for mask in range(16):
        frame = dict(mask=mask,packet=[0]+list(map(bits,(-1,0,2,1,0,2))))
        expected = [[idx] if mask&bit else [] for bit,idx in ((2,1),(4,2),(8,3),(1,5))]
        n,_ = replay(invoke,e,0x900000,frame,0,16,32,expected,faults=mask==15)
        check(n == sum((2 if bit==2 else 1) for bit in (1,2,4,8) if mask&bit), "visit count")
    print("PASS joined EE and checked Windows/ARM64 guest reads: 16 masks, all pools, 11 atomic failures")
    print("PASS 64 joined scene scenarios: scripted misses/hits and one/two-leaf triangles, frames, limits, notifications and budget")
