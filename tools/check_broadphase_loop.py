"""Run EE enumeration through the predicate; stub its two geometry calls."""
from pathlib import Path
from struct import unpack_from

M, TABLE, HEADS, SP = 0x10000, 0x5071C8, 0x20000, 0x70000
STAGES = ((2, 0, 0x34, 0), (2, 6, 0x34, 0), (4, 2, 0x44, 1),
          (8, 4, 0x54, 2), (1, 8, 0x20, 3))
PAIRS = ((0x2C, 0x30), (0x3E, 0x40), (0x4E, 0x50), (0x18, 0x1C))


def execute(image, mem, mask, accept, exclude, *, entry=0x2BD528, args=(), receiver=M):
    # Sparse (address, width) cells; only initialized cells may be accessed.
    r = [0] * 32
    r[4:11] = [receiver, 11, 12, exclude, 0x2F, 0x4F, mask]
    r[5:5+len(args)] = args
    r[29] = SP
    pc, pending, calls, geometry = entry, None, [], []
    f12 = None
    for _ in range(5000):
        if pc == 0:
            if r[29] != SP:
                raise AssertionError("stack imbalance")
            return calls, geometry, r[2]
        if pc == 0x2BCA40:
            calls.append(tuple(r[4:12]))
        if pc in (0x283E28, 0x2842F0):
            geometry.append((pc, *r[4:7], f12 if pc == 0x2842F0 else None))
            r[2], pc = accept(calls[-1][3]) if pc == 0x2842F0 else 0, r[31]
            continue
        if not (0x2BD528 <= pc <= 0x2BDA58 or 0x2C0520 <= pc <= 0x2C0544
                or 0x2BCA40 <= pc <= 0x2BCAD0 or 0x2B5520 <= pc <= 0x2B554C
                or 0x2B7FE0 <= pc <= 0x2B82C4 or 0x2B82D8 <= pc <= 0x2B82E8) or pc % 4:
            raise ValueError(hex(pc))
        w = unpack_from("<I", image, pc - 0x100000)[0]
        op, s, t, d = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31
        fn, shift, u = w & 63, w >> 6 & 31, w & 65535
        i = (u ^ 32768) - 32768
        a, b = r[s], r[t]
        after, pending = pc + 4 if pending is None else pending, None
        if op == 3:
            r[31], pending = pc+8, (w & 0x3FFFFFF) << 2
        elif op == 49 and t == 12:
            f12 = mem[a+i, 4]  # exact small integer-valued float fixture
        elif w == 0x460C6302:
            f12 *= f12
        elif op == 0 and fn in (8, 9):
            pending = a
            if fn == 9:
                r[d] = pc + 8
        elif op == 0:
            # Fixture pointers are positive; shifts and products use low words.
            r[d] = {0: b << shift, 2: b >> shift, 36: a & b,
                    3: ((b ^ 0x80000000) - 0x80000000) >> shift,
                    24: a*b, 33: a+b, 35: a-b, 42: int(a < b),
                    43: int(a < b), 45: a+b}[fn] & 0xFFFFFFFF
        elif op in (4, 5, 21):
            if (a == b) == (op == 4):
                pending = pc + 4 + 4*i
            elif op == 21:
                after = pc + 8
        elif op == 10:  # slti: fixture selectors are nonnegative
            r[t] = int(a < i)
        elif op in (9, 12, 13, 15):
            r[t] = {9: a+i, 12: a & u, 13: a | u, 15: u << 16}[op] & 0xFFFFFFFF
        elif op in (35, 37, 55):
            r[t] = mem[a+i, {35: 4, 37: 2, 55: 8}[op]]
        elif op in (40, 41, 43, 63):
            width = {40: 1, 41: 2, 43: 4, 63: 8}[op]
            if (a+i, width) not in mem:
                raise ValueError(f"unmapped store at {pc:08X}")
            mem[a+i, width] = b & ((1 << (8*width))-1)
        else:
            raise ValueError(hex(w))
        pc, r[0] = after, 0
    raise ValueError("instruction budget")


def case(image, mask, groups, counts, accept, filtered=False, consume=False):
    mem = {(M+0x84, 4): TABLE, (M+0xE0, 4): HEADS, (0x79F894, 2): len(groups),
           (M+6, 2): 123, (M+16, 1): 99}
    for slot in (0x11C, 0x108, 0xA8, 0xAC, 0xB0, 0xB4, 0x94, 0x98, 0x9C, 0xA0):
        mem[TABLE+slot, 4] = unpack_from("<I", image, TABLE+slot-0x100000)[0]
    for off in range(0, 32, 4):
        mem[SP-112+off, 4] = 0
    for off in range(32, 112, 8):
        mem[SP-112+off, 8] = 0
    local = SP-112-64
    for off in range(16, 56, 8):
        mem[local+off, 8] = 0
    expected, calls, geometry = {}, [], []
    accepted = [[] for _ in PAIRS]
    exclude = 0x40000 if filtered else 13
    for channel, (count, output) in enumerate(PAIRS):
        mem[M+count, 2] = counts[channel]
        expected[M+count, 2] = 0 if consume else counts[channel]
        mem[M+output, 4] = 0x1000000+channel*0x30000
    for g, row in enumerate(groups):
        mem[0x79F898+4*g, 4] = row
        for stage, (bit, head, field, channel) in enumerate(STAGES):
            base = mem[M+field, 4] = 0x80000+channel*0x10000
            first = 10*g+2*stage
            mem[HEADS+10*row+head, 2] = first if row else 65535
            if not row:
                continue
            for idx in (first, first+1):
                src = base+idx*(704 if channel == 0 else 12)
                mem[src, 2] = idx+1 if idx == first else 65535
                obj = 0x40000+idx*64
                if channel == 0:
                    mem[src+20, 4] = 0x30000+idx*4
                    mem[0x30000+idx*4, 4] = obj
                else:
                    mem[src+8, 4] = obj
                if mask & bit:
                    calls.append((M, 11, 12, obj, exclude, 0x2F, 0x4F, g))
                    if obj == exclude:
                        continue  # deliberately unmapped
                    holder = mem[obj+4, 4] = 0x50000+idx*64
                    mem[holder+16, 4] = 0x1F if filtered and idx % 4 == 1 else 0x20
                    if filtered and idx % 4 == 1:
                        continue
                    mem[holder+20, 4] = 0x0F if filtered and idx % 4 == 2 else 0x40
                    if filtered and idx % 4 == 2:
                        continue
                    shape = mem[holder+12, 4] = 0x60000+idx*64
                    mem[shape+56, 4] = -3.0
                    geometry.extend([(0x283E28, shape, obj+16, local, None),
                                     (0x2842F0, local, 11, 12, 9.0)])
                    if accept(obj):
                        accepted[channel].append(obj)
                        count, output = PAIRS[channel]
                        n = expected[M+count, 2]
                        addr = mem[M+output, 4]+2*n
                        mem[addr, 2], expected[addr, 2] = 65535, idx
                        expected[M+count, 2] = (n+1) & 65535
    total = sum(expected[M+c, 2] for c, _ in PAIRS) & 65535
    expected[M+6, 2], expected[M+16, 1] = total, int(bool(total))
    before = mem.copy()
    before.update(expected)
    def helper(pc, *args):
        return execute(image, mem, mask, accept, exclude, entry=pc, args=args)[2]

    if consume:
        helper(0x2B82D8)
        if any(mem[M+c, 2] for c, _ in PAIRS):
            raise AssertionError("query reset")
    actual, geo, result = execute(image, mem, mask, accept, exclude)
    diff = [k for k in before if not local <= k[0] < SP and before[k] != mem[k]]
    if diff or actual != calls or geo != geometry or result != int(bool(total)):
        raise AssertionError((mask, groups, diff, actual, calls))
    if consume:
        for selector, channel in enumerate((3, 0, 1, 2)):
            bit = helper(0x2B8118, selector)
            count = helper(0x2B80B0, selector)
            if bit != 1 << selector or count != len(accepted[channel]):
                raise AssertionError("consumer mask/count")
            for index, obj in enumerate(accepted[channel]):
                if helper(0x2B8180, index, selector) != obj:
                    raise AssertionError("consumer object")


if __name__ == "__main__":
    data = (Path(__file__).resolve().parents[1]/"analysis/stage2.bin").read_bytes()
    targets = {0xA8: 0x2B8228, 0xAC: 0x2B8250, 0xB0: 0x2B8278,
               0xB4: 0x2B82A0, 0x108: 0x2BCA40, 0x11C: 0x2C0520}
    for table in (TABLE, 0x507680):
        for slot, expected in targets.items():
            if unpack_from("<I", data, table-0x100000+slot)[0] != expected:
                raise ValueError(f"unexpected target at {table:08X}+{slot:X}")
    for mask in range(16):
        for predicate in (lambda obj: 0, lambda obj: 2, lambda obj: (obj >> 6) & 1):
            for filtered in (False, True):
                case(data, mask | 0x1F0, (42, 0, 2), (65535, 2, 3, 4), predicate, filtered)
    for counts in ((0, 0, 0, 0), (65535, 1, 0, 0), (1, 2, 3, 4)):
        case(data, 15, (), counts, lambda obj: 1)
    for mask in range(16):
        case(data, mask, (42, 0, 2), (1, 2, 3, 4), lambda obj: 1, consume=True)
    print("PASS 99 EE broadphase cases: mapped groups, five lists, predicate gates, appends, totals; geometry stubbed")
    print("PASS 16 EE reset/enumeration/consumer cases: selector masks, counts, indices and objects")
