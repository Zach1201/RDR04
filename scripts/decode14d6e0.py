#!/usr/bin/env python3
"""Decode the raw EE words of analysis/scene-helper-14d6e0.txt.

The bundled disassembler leaves MMI / COP2 / SPECIAL words as "opcode=18" or
"mmi fn=40".  This decodes them from the hex so the vector math can be read.
Tables follow ps2tek (psi-rockin.github.io/ps2tek) and the PCSX2 COP2 tables.

Usage: python3 -I decode14d6e0.py <listing>
"""
import re
import sys

R = ["zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
     "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
     "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
     "t8", "t9", "k0", "k1", "gp", "sp", "s8", "ra"]

SPECIAL = {0x00: "sll", 0x02: "srl", 0x03: "sra", 0x04: "sllv", 0x06: "srlv",
           0x07: "srav", 0x08: "jr", 0x09: "jalr", 0x0A: "movz", 0x0B: "movn",
           0x10: "mfhi", 0x11: "mthi", 0x12: "mflo", 0x13: "mtlo",
           0x14: "dsllv", 0x16: "dsrlv", 0x17: "dsrav",
           0x18: "mult", 0x19: "multu", 0x1A: "div", 0x1B: "divu",
           0x20: "add", 0x21: "addu", 0x22: "sub", 0x23: "subu", 0x24: "and",
           0x25: "or", 0x26: "xor", 0x27: "nor",
           0x29: "movci"}
SPECIAL.update({0x28: "?28", 0x29: "movci", 0x2A: "slt", 0x2B: "sltu",
                0x2C: "dadd", 0x2D: "daddu", 0x2E: "dsub", 0x2F: "dsubu",
                0x30: "tge", 0x31: "tgeu", 0x32: "tlt", 0x33: "tltu",
                0x34: "teq", 0x36: "tne",
                0x38: "dsll", 0x3A: "dsrl", 0x3B: "dsra", 0x3C: "dsll32",
                0x3E: "dsrl32", 0x3F: "dsra32"})
REGIMM = {0x00: "bltz", 0x01: "bgez", 0x02: "bltzl", 0x03: "bgezl",
          0x08: "tgei", 0x09: "tgeiu", 0x0A: "tlti", 0x0B: "tltiu", 0x0C: "teqi",
          0x0E: "tnei", 0x10: "bltzal", 0x11: "bgezal", 0x12: "bltzall",
          0x13: "bgezall", 0x18: "mtsab", 0x19: "mtsah"}
MMI = {0x00: "madd", 0x01: "maddu", 0x04: "plzcw", 0x08: "mmi0", 0x09: "mmi2",
       0x10: "mfhi1", 0x11: "mthi1", 0x12: "mflo1", 0x13: "mtlo1",
       0x18: "mult1", 0x19: "multu1", 0x1A: "div1", 0x1B: "divu1",
       0x20: "madd1", 0x21: "maddu1", 0x28: "mmi1", 0x29: "mmi3",
       0x30: "pmfhl", 0x31: "pmthl", 0x34: "psllh", 0x35: "psrlh", 0x36: "psrah",
       0x3C: "psllw", 0x3D: "psrlw", 0x3E: "psraw"}
MMI0 = ["paddw", "psubw", "pcgtw", "pmaxw", "paddh", "psubh", "pcgth", "pmaxh",
        "paddb", "psubb", "pcgtb", "?", "?", "?", "?", "?",
        "paddsw", "psubsw", "pextlw", "ppacw", "paddsh", "psubsh", "pextlh", "ppach",
        "paddsb", "psubsb", "pextlb", "ppacb", "?", "?", "pext5", "ppac5"]
MMI2 = ["pmaddw", "?", "psllvw", "psrlvw", "pmsubw", "?", "?", "?",
        "pmfhi", "pmflo", "pinth", "?", "pmultw", "pdivw", "pcpyld", "?",
        "pmaddh", "phmadh", "pand", "pxor", "pmsubh", "phmsbh", "?", "?",
        "?", "?", "pexeh", "prevh", "pmulth", "pdivbw", "pexew", "prot3w"]
MMI1 = ["?", "pabsw", "pceqw", "pminw", "padsbh", "pabsh", "pceqh", "pminh",
        "?", "?", "pceqb", "?", "?", "?", "?", "?",
        "padduw", "psubuw", "pextuw", "?", "padduh", "psubuh", "pextuh", "?",
        "paddub", "psubub", "pextub", "qfsrv", "?", "?", "?", "?"]
MMI3 = ["pmadduw", "?", "?", "psravw", "?", "?", "?", "?",
        "pmthi", "pmtlo", "pinteh", "?", "pmultuw", "pdivuw", "pcpyud", "?",
        "?", "?", "por", "pnor"]
PMFHL = {0x00: "pmfhl.lw", 0x01: "pmfhl.uw", 0x02: "pmfhl.slw", 0x03: "?pmfhl.3",
         0x04: "pmfhl.lh", 0x05: "pmfhl.uh", 0x06: "pmfhl.sh"}
COP2_SPECIAL1 = ["vadd.x", "vadd.y", "vadd.z", "vadd.w", "vsub.x", "vsub.y", "vsub.z", "vsub.w",
                 "vmadd.x", "vmadd.y", "vmadd.z", "vmadd.w", "vmsub.x", "vmsub.y", "vmsub.z", "vmsub.w",
                 "vmax.x", "vmax.y", "vmax.z", "vmax.w", "vmini.x", "vmini.y", "vmini.z", "vmini.w",
                 "vmul.x", "vmul.y", "vmul.z", "vmul.w", "vmulq", "vmaxi", "vmuli", "vminii",
                 "vaddq", "vmaddq", "vaddi", "vmaddi", "vsubq", "vmsubq", "vsubi", "vmsubi",
                 "vadd", "vmadd", "vmul", "vmax", "vsub", "vmsub", "vopmsub", "vmini",
                 "viadd", "visub", "viaddi", "?", "viand", "vior", "?", "?"]
COP2_SPECIAL2 = ["vadda.x", "vadda.y", "vadda.z", "vadda.w", "vsuba.x", "vsuba.y", "vsuba.z", "vsuba.w",
                 "vmadda.x", "vmadda.y", "vmadda.z", "vmadda.w", "vmsuba.x", "vmsuba.y", "vmsuba.z", "vmsuba.w",
                 "vitof0", "vitof4", "vitof12", "vitof15", "vftoi0", "vftoi4", "vftoi12", "vftoi15",
                 "vmula.x", "vmula.y", "vmula.z", "vmula.w", "vmulaq", "vabs", "vmulai", "vclipw",
                 "vaddaq", "vmaddaq", "vaddai", "vmaddai", "vsubaq", "vmsubaq", "vsubai", "vmsubai",
                 "vadda", "vmadda", "vmula", "?", "vsuba", "vmsuba", "vopmula", "vnop",
                 "vmove", "vmr32", "?", "?", "vlqi", "vsqi", "vlqd", "vsqd",
                 "vdiv", "vsqrt", "vrsqrt", "vwaitq", "vmtir", "vmfir", "vilwr", "viswr",
                 "vrnext", "vrget", "vrinit", "vrxor"] + ["?"] * 44
COP1_S = {0x00: "add", 0x01: "sub", 0x02: "mul", 0x03: "div", 0x04: "sqrt",
          0x05: "abs", 0x06: "mov", 0x07: "neg", 0x0C: "round.w", 0x0D: "trunc.w",
          0x0E: "ceil.w", 0x0F: "floor.w", 0x11: "cvt.d", 0x14: "cvt.s",
          0x24: "cvt.w"}
COP1_CMP = {0x30: "f", 0x31: "un", 0x32: "eq", 0x33: "ueq", 0x34: "olt", 0x35: "ult",
            0x36: "ole", 0x37: "ule", 0x38: "sf", 0x39: "ngle", 0x3A: "seq",
            0x3B: "ngl", 0x3C: "lt", 0x3D: "nge", 0x3E: "le", 0x3F: "ngt"}
LOADS = {0x20: "lb", 0x21: "lh", 0x22: "lwl", 0x23: "lw", 0x24: "lbu", 0x25: "lhu",
         0x26: "lwr", 0x27: "lwu", 0x28: "sb", 0x29: "sh", 0x2A: "swl", 0x2B: "sw",
         0x2C: "sdl", 0x2D: "sdr", 0x2E: "swr", 0x31: "lwc1", 0x35: "ldc1",
         0x37: "ld", 0x38: "sc", 0x39: "swc1", 0x3D: "sdc1", 0x3F: "sd",
         0x1A: "ldl", 0x1B: "ldr", 0x1E: "lq", 0x1F: "sq", 0x1F + 0: "sq"}
LOADS[0x1E] = "lq"
LOADS[0x1F] = "sq"
# ps2tek: 0x78 (opcode 0x1E) = LQ, 0x7C (opcode 0x1F) = SQ.
BC = {0x04: "beq", 0x05: "bne", 0x06: "blez", 0x07: "bgtz", 0x14: "beql", 0x15: "bnel",
      0x16: "blezl", 0x17: "bgtzl"}
ARITH = {0x08: "addi", 0x09: "addiu", 0x0A: "slti", 0x0B: "sltiu", 0x0C: "andi",
         0x0D: "ori", 0x0E: "xori", 0x0F: "lui", 0x18: "daddi", 0x19: "daddiu"}
F = ["f%d" % i for i in range(32)]


def fields(w):
    return ((w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31, w & 63)


def decode(w, pc):
    op = w >> 26
    rs, rt, rd, sa, fn = fields(w)
    imm = w & 0xFFFF
    simm = imm - 0x10000 if imm & 0x8000 else imm
    if op == 0:
        m = SPECIAL.get(fn)
        if m in ("sll", "srl", "sra", "dsll", "dsrl", "dsra", "dsll32", "dsrl32", "dsra32"):
            return f"{m} {R[rd]},{R[rt]},{sa}"
        if m in ("sllv", "srlv", "srav", "dsllv", "dsrlv", "dsrav"):
            return f"{m} {R[rd]},{R[rt]},{R[rs]}"
        if m == "jr":
            return f"jr {R[rs]}"
        if m == "jalr":
            return f"jalr {R[rd]},{R[rs]}"
        if m in ("movz", "movn"):
            return f"{m} {R[rd]},{R[rs]},{R[rt]}"
        if m in ("mfhi", "mflo", "mthi", "mtlo"):
            return f"{m} {R[rd]}" if m.startswith("mf") else f"{m} {R[rs]}"
        if m in ("mult", "multu", "div", "divu", "dmult", "dmultu", "ddiv", "ddivu"):
            return f"{m} {R[rs]},{R[rt]}"
        if m:
            return f"{m} {R[rd]},{R[rs]},{R[rt]}"
        return f"special? fn={fn:#x}"
    if op == 1:
        m = REGIMM.get(rt)
        if m in ("mtsab", "mtsah"):
            return f"{m} {R[rs]},{imm:#x}"
        if m:
            return f"{m} {R[rs]},{simm} -> {pc + 4 + 4 * simm:08X}"
        return f"regimm? rt={rt} {R[rs]},{simm}"
    if op == 0x1C:
        m = MMI.get(fn)
        if m == "mmi0":
            return f"{MMI0[sa] if sa < len(MMI0) else '?'} {R[rd]},{R[rs]},{R[rt]}"
        if m == "mmi2":
            return f"{MMI2[sa] if sa < len(MMI2) else '?'} {R[rd]},{R[rs]},{R[rt]}"
        if m == "mmi1":
            return f"{MMI1[sa] if sa < len(MMI1) else '?'} {R[rd]},{R[rs]},{R[rt]}"
        if m == "mmi3":
            return f"{MMI3.get(sa, 'mmi3?')} {R[rd]},{R[rs]},{R[rt]}"
        if m == "pmfhl":
            return f"{PMFHL.get(sa, 'pmfhl?')} {R[rd]}"
        if m == "pmthl":
            return f"pmthl {R[rt]}"
        if m in ("psllh", "psrlh", "psrah", "psllw", "psrlw", "psraw"):
            return f"{m} {R[rd]},{R[rt]},{sa}"
        if m in ("mfhi1", "mflo1"):
            return f"{m} {R[rd]}"
        if m in ("mthi1", "mtlo1"):
            return f"{m} {R[rs]}"
        if m in ("mult1", "multu1", "div1", "divu1", "madd1", "maddu1", "madd", "maddu"):
            return f"{m} {R[rs]},{R[rt]}"
        if m == "plzcw":
            return f"plzcw {R[rd]},{R[rs]}"
        return f"mmi? fn={fn:#x}"
    if op == 0x12:
        dest = (w >> 21) & 15
        xyzw = "".join(c for i, c in enumerate("xyzw") if dest & (8 >> i))
        if rs == 1:
            return f"qmfc2 {R[rt]},vf{rd}"
        if rs == 5:
            return f"qmtc2 {R[rt]},vf{rd}"
        if rs == 2:
            return f"cfc2 {R[rt]},vi{rd}"
        if rs == 6:
            return f"ctc2 {R[rt]},vi{rd}"
        if rs == 8:
            return f"bc2{['f','t','fl','tl'][rt & 3]} {simm} -> {pc + 4 + 4 * simm:08X}"
        if 0x10 <= rs <= 0x1F:
            fd, fs, ft = sa, rd, rt  # VU macro fields: fd=sa, fs=rd, ft=rt
            bcname = {0: "x", 1: "y", 2: "z", 3: "w"}
            if fn >= 0x3C:
                index = (sa << 2) | (w & 3)
                name = COP2_SPECIAL2[index] if index < len(COP2_SPECIAL2) else "?"
            else:
                name = COP2_SPECIAL1[fn]
            if name in ("vdiv", "vsqrt", "vrsqrt", "vwaitq"):
                fsf = (w >> 21) & 3
                ftf = (w >> 23) & 3
                return f"{name} Q,vf{fs}.{bcname[fsf]},vf{ft}.{bcname[ftf]}"
            bc = ""
            if name.endswith((".x", ".y", ".z", ".w")) and name not in ("vabs", "vmove", "vmr32"):
                bc = "[" + bcname[w & 3] + "]"
            return f"{name}.{xyzw:<4} vf{fd},vf{fs},vf{ft}{bc}"
        return f"cop2? rs={rs:#x}"
    if op == 0x11:
        fmt = rs
        if fmt == 16:
            if fn in COP1_S:
                fd, fs, ft = sa, rd, rt
                if fn <= 3:
                    return f"{COP1_S[fn]}.s {F[fd]},{F[fs]},{F[ft]}"
                return f"{COP1_S[fn]}.s {F[fd]},{F[fs]}"
            if fn & 0x30 == 0x30:
                return f"c.{COP1_CMP.get(fn, '?')}.s {F[rd]},{F[rt]}"
            if fn == 0x06:
                return f"mov.s {F[rd]},{F[sa]}"
            return f"cop1.s? fn={fn:#x} f{sa},f{rd},f{rt}"
        if fmt == 8:
            return f"bc1{['f','t','fl','tl'][rt & 3]} {simm} -> {pc + 4 + 4 * simm:08X}"
        if fmt == 0x00:
            return f"mfc1 {R[rt]},{F[rd]}"
        if fmt == 0x04:
            return f"mtc1 {R[rt]},{F[rd]}"
        return f"cop1? fmt={fmt:#x}"
    if op in (0x02, 0x03):
        return f"{'j' if op == 2 else 'jal'} {((pc + 4) & 0xF0000000 | (w & 0x3FFFFFF) << 2):08X}"
    if op in BC:
        return f"{BC[op]} {R[rs]},{R[rt]},{simm} -> {pc + 4 + 4 * simm:08X}"
    if op in ARITH:
        return f"{ARITH[op]} {R[rt]},{R[rs]},{simm}"
    if op in LOADS:
        return f"{LOADS[op]} {R[rt]},{simm}({R[rs]})"
    return f"op? {op:#x}"


def main():
    for line in open(sys.argv[1], encoding="utf-8-sig"):
        m = re.match(r"^([0-9A-F]{8}): ([0-9A-F]{8})\s+(.*)$", line.rstrip("\n"))
        if not m:
            continue
        pc = int(m.group(1), 16)
        w = int(m.group(2), 16)
        print(f"{m.group(1)}: {m.group(2)}  {decode(w, pc)}")


if __name__ == "__main__":
    main()
