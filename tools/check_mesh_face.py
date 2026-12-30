"""Replay a reviewed 002ACDDC stop through the checked leaf and face readers."""
import json
from struct import pack, unpack

from check_joined_ee import Fixture, sparse_blob
from check_segment_box import ROOT, bits, check


def run(invoke):
    capture=json.loads((ROOT/"analysis/scene-o8ybhq7a/paused.json").read_text())
    state=capture["values"]
    check(state["counter"]==state["counter_end"]==3467,"face clock")
    f,=capture["query_frames"]
    mesh=f["mesh"]
    h=mesh["header"]
    # PC 002ACDDC, SP 01F7F4E0, s0=88D, s1=01146E98, s4=010E78B0, v0=1.
    check((f["requested_pc"],f["query_sp"],f["last_index"],f["last_leaf"],f["candidate"])==
          (0x2acddc,0x1f7f600,2189,0x1146e98,0x10e78b0),"reviewed registers")
    check(h[27]+32*f["last_index"]==mesh["face"] and h[31]==f["root"] and
          f["leaf_words"][7]==f["leaf_table"] and f["leaf_indices"]==list(range(2189,2195)),
          "mesh addresses")
    check(h[26]+12*h[19]==h[27] and h[27]+32*h[20]==h[28],"observed mesh extents")
    mem=Fixture()
    mem.words(f["candidate"],h)
    mem.words(f["last_leaf"],f["leaf_words"])
    mem.words(f["leaf_table"],f["leaf_table_words"])
    for i,idx in enumerate(f["leaf_indices"]):
        mem.write(f["leaf_table"]+26+2*i,2,idx)
    mem.words(mesh["face"],f["face_words"])
    for i,xyz in mesh["vertices"].items():
        mem.words(h[26]+12*int(i),xyz)
    blob=sparse_blob(mem)
    args=[f["candidate"],f["last_leaf"],f["last_index"],h[20],h[19],*f["local"][1:],bits(1)]
    packet=pack("<12I",*args)
    status,data=invoke("probe_mesh_face",packet,b"\xcd"*36,blob)
    actual=unpack("<9I",data[1].raw)
    expected=(*f["result"][1:9],f["result"][10]&255)
    check(f["helper_scratch"]==[0x40e9b2fd,0xc1a60bda,0x3e85431a] and
          expected[6:8]==(f["helper_scratch"][2],f["helper_scratch"][1]^0x80000000),
          "helper fraction and negated end distance")
    check(status==1 and actual==expected,f"mesh face {status=} {actual=} {expected=}")
    print("PASS live leaf 01146E98 face 2189: Windows/ARM64 point, normal, fraction, scalar and flag")

    def atomic(label,query=args,snapshot=blob,want=-1):
        buffers=[pack("<12I",*query),b"\xcd"*36,snapshot]
        status,data=invoke("probe_mesh_face",*buffers)
        check(status==want and [b.raw for b in data]==buffers,
              f"mesh face {label}: {status=} {want=}, expected unchanged buffers")

    third=f["face_words"][5]&0xffff
    for label,field,bad in (
        ("unaligned receiver",0,f["candidate"]+1),
        ("face at capacity",3,f["last_index"]),
        ("vertex at capacity",4,third),
        ("oversized face count",3,65537),
        ("oversized vertex count",4,65537),
    ):
        query=args.copy()
        query[field]=bad
        atomic(label,query)

    for field,name in ((26,"vertices"),(27,"faces")):
        address=f["candidate"]+4*field
        for bad in (0,h[field]+1,0xfffffffc):
            mem.write(address,4,bad)
            atomic(f"{name} pointer {bad:#x}",snapshot=sparse_blob(mem))
        mem.write(address,4,h[field])

    vertex=h[26]+12*third
    mem.cells.difference_update(range(vertex,vertex+12))
    atomic("missing third vertex",snapshot=sparse_blob(mem))
    atomic("hit beyond limit",args[:-1]+[bits(0.125)],want=0)
    print("PASS atomic mesh errors and fraction-limit miss")
