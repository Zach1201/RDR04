#include "ee_cpu.h"

#include <limits.h>
#include <stddef.h>

static float float_from_bits(uint32_t bits) {
    union { uint32_t bits; float value; } raw = {bits};
    return raw.value;
}

static uint32_t float_to_bits(float value) {
    union { uint32_t bits; float value; } raw;
    raw.value = value;
    return raw.bits;
}

static uint64_t sx32(uint32_t value) {
    return (uint64_t)(int64_t)(int32_t)value;
}

static int load_u32(const EEMemory *memory, uint32_t address, uint32_t *value) {
    return !(address & 3u) && ee_memory_read_u32(memory, address, value);
}

static int store_u32(EEMemory *memory, uint32_t address, uint32_t value) {
    return !(address & 3u) && ee_memory_write_u32(memory, address, value);
}

static int read_bytes(const EEMemory *memory, uint32_t address, void *out,
                      uint32_t size) {
    return ee_memory_read(memory, address, out, size);
}

static int write_bytes(EEMemory *memory, uint32_t address, const void *data,
                       uint32_t size) {
    return ee_memory_write(memory, address, data, size);
}

static int write_u64(EEMemory *memory, uint32_t address, uint64_t value) {
    uint8_t bytes[8];
    for (unsigned i = 0; i < sizeof bytes; ++i)
        bytes[i] = (uint8_t)(value >> (i * 8));
    return !(address & 7u) && write_bytes(memory, address, bytes, sizeof bytes);
}

static int read_u64(const EEMemory *memory, uint32_t address, uint64_t *value) {
    uint8_t bytes[8];
    if ((address & 7u) || !read_bytes(memory, address, bytes, sizeof bytes))
        return 0;
    *value = 0;
    for (unsigned i = 0; i < sizeof bytes; ++i)
        *value |= (uint64_t)bytes[i] << (i * 8);
    return 1;
}

static int read_value(const EEMemory *memory, uint32_t address,
                      EEValue128 *value) {
    uint8_t bytes[16];
    if ((address & 15u) || !read_bytes(memory, address, bytes, sizeof bytes))
        return 0;
    value->lo = value->hi = 0;
    for (unsigned i = 0; i < 8; ++i) {
        value->lo |= (uint64_t)bytes[i] << (i * 8);
        value->hi |= (uint64_t)bytes[i + 8] << (i * 8);
    }
    return 1;
}

static int write_value(EEMemory *memory, uint32_t address,
                       const EEValue128 *value) {
    uint8_t bytes[16];
    if (address & 15u)
        return 0;
    for (unsigned i = 0; i < 8; ++i) {
        bytes[i] = (uint8_t)(value->lo >> (i * 8));
        bytes[i + 8] = (uint8_t)(value->hi >> (i * 8));
    }
    return write_bytes(memory, address, bytes, sizeof bytes);
}

static void set32(EECpu *cpu, unsigned reg, uint32_t value) {
    if (reg)
        cpu->gpr[reg] = (EEValue128){sx32(value), 0};
}

static void set64(EECpu *cpu, unsigned reg, uint64_t value) {
    if (reg)
        cpu->gpr[reg] = (EEValue128){value, 0};
}

static uint32_t reg32(const EECpu *cpu, unsigned reg) {
    return (uint32_t)cpu->gpr[reg].lo;
}

static EECpuResult fail(EECpu *cpu, uint32_t pc, uint32_t instruction) {
    cpu->fault_pc = pc;
    cpu->instruction = instruction;
    cpu->faulted = 1;
    return EE_CPU_FAULT;
}

int ee_cpu_init(EECpu *cpu, EEMemory *memory, uint32_t entry,
                EECpuSyscall syscall, void *syscall_context) {
    if (!cpu || !memory || !ee_memory_contains(memory, entry, 4) || (entry & 3u))
        return 0;
    *cpu = (EECpu){0};
    cpu->memory = memory;
    cpu->pc = entry;
    cpu->next_pc = entry + 4;
    cpu->instruction_limit = EE_CPU_DEFAULT_LIMIT;
    cpu->syscall = syscall;
    cpu->syscall_context = syscall_context;
    return 1;
}

static int32_t s32(uint64_t value) {
    return (int32_t)(uint32_t)value;
}

static int add_overflows_i64(int64_t a, int64_t b) {
    return (b > 0 && a > INT64_MAX - b) ||
           (b < 0 && a < INT64_MIN - b);
}

static int sub_overflows_i64(int64_t a, int64_t b) {
    return (b < 0 && a > INT64_MAX + b) ||
           (b > 0 && a < INT64_MIN + b);
}

EECpuResult ee_cpu_run(EECpu *cpu, uint32_t instruction_budget) {
    if (!cpu || !cpu->memory || cpu->faulted)
        return EE_CPU_FAULT;
    if (cpu->halted)
        return EE_CPU_HALTED;

    for (uint32_t spent = 0; spent < instruction_budget; ++spent) {
        if (cpu->steps >= cpu->instruction_limit)
            return EE_CPU_BUDGET;
        uint32_t pc = cpu->pc, word;
        if ((pc & 3u) || !load_u32(cpu->memory, pc, &word))
            return fail(cpu, pc, 0);
        cpu->instruction = word;
        ++cpu->steps;

        const unsigned op = word >> 26;
        const unsigned rs = (word >> 21) & 31u;
        const unsigned rt = (word >> 16) & 31u;
        const unsigned rd = (word >> 11) & 31u;
        const unsigned sa = (word >> 6) & 31u;
        const unsigned fn = word & 63u;
        const uint32_t imm = word & 0xffffu;
        const int32_t simm = (int16_t)imm;
        const uint32_t address = reg32(cpu, rs) + (uint32_t)simm;
        const uint32_t following = cpu->next_pc;
        uint32_t after = following + 4;
        int branch = 0, annul = 0;
        uint64_t a = cpu->gpr[rs].lo, b = cpu->gpr[rt].lo;
        uint32_t x = (uint32_t)a, y = (uint32_t)b, loaded;

        if (op == 0) {
            switch (fn) {
            case 0: set32(cpu, rd, y << sa); break;
            case 2: set32(cpu, rd, y >> sa); break;
            case 3: set32(cpu, rd, (uint32_t)(s32(b) >> sa)); break;
            case 4: set32(cpu, rd, y << (x & 31u)); break;
            case 6: set32(cpu, rd, y >> (x & 31u)); break;
            case 7: set32(cpu, rd, (uint32_t)(s32(b) >> (x & 31u))); break;
            case 8:
                if (cpu->delay_slot) return fail(cpu, pc, word);
                after = (uint32_t)a;
                branch = 1;
                break;
            case 9:
                if (cpu->delay_slot) return fail(cpu, pc, word);
                if (rd) set64(cpu, rd, (uint32_t)(pc + 8));
                after = (uint32_t)a;
                branch = 1;
                break;
            case 10: if (!y) cpu->gpr[rd] = cpu->gpr[rs]; break;
            case 11: if (y) cpu->gpr[rd] = cpu->gpr[rs]; break;
            case 12: {
                uint32_t number = (word >> 6) & 0xfffffu;
                if (!number) number = reg32(cpu, 3);
                cpu->syscall_number = number;
                cpu->fault_pc = pc;
                if (cpu->delay_slot) return fail(cpu, pc, word);
                int handled = cpu->syscall
                    ? cpu->syscall(cpu->syscall_context, cpu, number) : 0;
                if (handled < 0) return fail(cpu, pc, word);
                if (!handled) return EE_CPU_SYSCALL_UNHANDLED;
                break;
            }
            case 13:
                cpu->halted = 1;
                return EE_CPU_HALTED;
            case 15: break; /* SYNC/SYNC.P: no concurrent EE bus clients */
            case 16: set64(cpu, rd, cpu->hi); break;
            case 17: cpu->hi = a; break;
            case 18: set64(cpu, rd, cpu->lo); break;
            case 19: cpu->lo = a; break;
            case 24: {
                int64_t product = (int64_t)(int32_t)x * (int64_t)(int32_t)y;
                cpu->lo = (uint32_t)product;
                cpu->hi = (uint32_t)((uint64_t)product >> 32);
                break;
            }
            case 25: {
                uint64_t product = (uint64_t)x * y;
                cpu->lo = (uint32_t)product;
                cpu->hi = (uint32_t)(product >> 32);
                break;
            }
            case 32: {
                int64_t sum = (int64_t)(int32_t)x + (int64_t)(int32_t)y;
                if (sum < INT32_MIN || sum > INT32_MAX) return fail(cpu, pc, word);
                set32(cpu, rd, (uint32_t)sum);
                break;
            }
            case 33: set32(cpu, rd, x + y); break;
            case 34: {
                int64_t difference = (int64_t)(int32_t)x - (int64_t)(int32_t)y;
                if (difference < INT32_MIN || difference > INT32_MAX)
                    return fail(cpu, pc, word);
                set32(cpu, rd, (uint32_t)difference);
                break;
            }
            case 35: set32(cpu, rd, x - y); break;
            case 36: set32(cpu, rd, x & y); break;
            case 37: set32(cpu, rd, x | y); break;
            case 38: set32(cpu, rd, x ^ y); break;
            case 39: set32(cpu, rd, ~(x | y)); break;
            case 42: set32(cpu, rd, s32(a) < s32(b)); break;
            case 43: set32(cpu, rd, x < y); break;
            case 44:
                if (add_overflows_i64((int64_t)a, (int64_t)b))
                    return fail(cpu, pc, word);
                set64(cpu, rd, a + b);
                break;
            case 45: set64(cpu, rd, a + b); break;
            case 46:
                if (sub_overflows_i64((int64_t)a, (int64_t)b))
                    return fail(cpu, pc, word);
                set64(cpu, rd, a - b);
                break;
            case 47: set64(cpu, rd, a - b); break;
            case 56: set64(cpu, rd, b << sa); break;
            case 58: set64(cpu, rd, b >> sa); break;
            case 59: set64(cpu, rd, (uint64_t)((int64_t)b >> sa)); break;
            case 60: set64(cpu, rd, b << (sa + 32)); break;
            case 62: set64(cpu, rd, b >> (sa + 32)); break;
            case 63: set64(cpu, rd, (uint64_t)((int64_t)b >> (sa + 32))); break;
            default: return fail(cpu, pc, word);
            }
        } else if (op == 1 || op == 4 || op == 5 || op == 6 || op == 7 ||
                   op == 20 || op == 21) {
            int take = 0;
            if (op == 1) {
                if (rt == 0) take = s32(a) < 0;
                else if (rt == 1) take = s32(a) >= 0;
                else if (rt == 16 || rt == 17) {
                    take = rt == 16 ? s32(a) < 0 : s32(a) >= 0;
                    if (take) set64(cpu, 31, (uint32_t)(pc + 8));
                } else if (rt == 24 || rt == 25) {
                    if (x || imm) return fail(cpu, pc, word);
                    cpu->sa_control = 0;
                } else return fail(cpu, pc, word);
            } else if (op == 4 || op == 20) take = x == y;
            else if (op == 5 || op == 21) take = x != y;
            else if (op == 6) take = s32(a) <= 0;
            else take = s32(a) > 0;
            if (cpu->delay_slot) return fail(cpu, pc, word);
            if (take) after = following + ((uint32_t)simm << 2);
            else if (op == 20 || op == 21) {
                after += 4;
                annul = 1;
            } else branch = 1;
            if (take) branch = 1;
        } else if (op == 2 || op == 3) {
            if (cpu->delay_slot) return fail(cpu, pc, word);
            if (op == 3) set64(cpu, 31, (uint32_t)(pc + 8));
            after = ((pc + 4) & 0xf0000000u) | ((word & 0x03ffffffu) << 2);
            branch = 1;
        } else if (op == 8) {
            int64_t sum = (int64_t)(int32_t)x + simm;
            if (sum < INT32_MIN || sum > INT32_MAX) return fail(cpu, pc, word);
            set32(cpu, rt, (uint32_t)sum);
        } else if (op == 9) set32(cpu, rt, x + (uint32_t)simm);
        else if (op == 10) set32(cpu, rt, s32(a) < simm);
        else if (op == 11) set32(cpu, rt, x < (uint32_t)simm);
        else if (op == 12) set32(cpu, rt, x & imm);
        else if (op == 13) set32(cpu, rt, x | imm);
        else if (op == 14) set32(cpu, rt, x ^ imm);
        else if (op == 15) set32(cpu, rt, imm << 16);
        else if (op == 16) {
            if (word == UINT32_C(0x42000038)) {
                /* EI: the CPU has no asynchronous interrupt source yet. */
                cpu->cop0[12] |= 1u;
            } else if (rs == 0) {
                /* CP0 Count is a deterministic instruction counter; timing and
                   interrupt delivery remain explicit platform services. */
                set32(cpu, rt, rd == 9 ? cpu->steps : cpu->cop0[rd]);
            } else if (rs == 4) cpu->cop0[rd] = x;
            else return fail(cpu, pc, word);
        } else if (op == 17) {
            if (rs == 0) set32(cpu, rt, cpu->fpr[rd]);
            else if (rs == 4) cpu->fpr[rd] = x;
            else if (rs == 6 && rd == 31) cpu->fcr31 = x;
            else if (rs == 8 && rt <= 3) {
                int take = ((cpu->fcr31 & 0x00800000u) != 0) == ((rt & 1u) != 0);
                if (cpu->delay_slot) return fail(cpu, pc, word);
                if (take) after = following + ((uint32_t)simm << 2);
                else if (rt >= 2) { after += 4; annul = 1; }
                else branch = 1;
                if (take) branch = 1;
            } else if (rs == 16 || rs == 20) {
                unsigned fmt = rs;
                unsigned fd = (word >> 6) & 31u;
                float fs = float_from_bits(cpu->fpr[rd]);
                float ft = float_from_bits(cpu->fpr[rt]);
                float fa = float_from_bits(cpu->fpu_acc);
                float fr = 0.0f;
                int fp_done = 0;
                if (fmt == 16) {
                    switch (fn) {
                    case 0: fr = fs + ft; break;
                    case 1: fr = fs - ft; break;
                    case 2: fr = fs * ft; break;
                    case 3: fr = fs / ft; break;
                    case 5: cpu->fpr[fd] = cpu->fpr[rd] & UINT32_C(0x7fffffff); fp_done = 1; break;
                    case 6: fr = fs; break;
                    case 7: cpu->fpr[fd] = cpu->fpr[rd] ^ UINT32_C(0x80000000); fp_done = 1; break;
                    case 24: cpu->fpu_acc = float_to_bits(fs + ft); fp_done = 1; break;
                    case 25: cpu->fpu_acc = float_to_bits(fs - ft); fp_done = 1; break;
                    case 26: cpu->fpu_acc = float_to_bits(fs * ft); fp_done = 1; break;
                    case 28: fr = fa + fs * ft; break;
                    case 29: fr = fa - fs * ft; break;
                    case 30: cpu->fpu_acc = float_to_bits(fa + fs * ft); fp_done = 1; break;
                    case 31: cpu->fpu_acc = float_to_bits(fa - fs * ft); fp_done = 1; break;
                    case 50: cpu->fcr31 = (cpu->fcr31 & ~0x00800000u) | (fs == ft ? 0x00800000u : 0); fp_done = 1; break;
                    case 52: cpu->fcr31 = (cpu->fcr31 & ~0x00800000u) | (fs < ft ? 0x00800000u : 0); fp_done = 1; break;
                    case 54: cpu->fcr31 = (cpu->fcr31 & ~0x00800000u) | (fs <= ft ? 0x00800000u : 0); fp_done = 1; break;
                    case 36:
                        if (fs < -2147483648.0f || fs >= 2147483648.0f)
                            return fail(cpu, pc, word);
                        cpu->fpr[fd] = (uint32_t)(int32_t)fs;
                        fp_done = 1;
                        break;
                    default: return fail(cpu, pc, word);
                    }
                } else {
                    fr = (float)(int32_t)cpu->fpr[rd];
                }
                if (!fp_done) cpu->fpr[fd] = float_to_bits(fr);
            } else return fail(cpu, pc, word);
        } else if (op == 24) {
            if (add_overflows_i64((int64_t)a, simm)) return fail(cpu, pc, word);
            set64(cpu, rt, a + (uint64_t)(int64_t)simm);
        } else if (op == 25) set64(cpu, rt, a + (uint64_t)(int64_t)simm);
        else if (op == 26 || op == 27 || op == 34 || op == 38 ||
                 op == 44 || op == 45 || op == 46) {
            /* Unaligned merge instructions are not needed by the reviewed
               startup path; rejecting them is safer than guessing EE byte order. */
            return fail(cpu, pc, word);
        } else if (op == 28) {
            if (fn == 16) set64(cpu, rd, cpu->hi1);       /* MFHI1 */
            else if (fn == 17) cpu->hi1 = a;              /* MTHI1 */
            else if (fn == 18) set64(cpu, rd, cpu->lo1);  /* MFLO1 */
            else if (fn == 19) cpu->lo1 = a;              /* MTLO1 */
            /* MMI2 function 40, sa=16 is PMADDH. */
            else if (fn == 40 && sa == 16) {
                uint32_t lanes[4];
                for (unsigned lane = 0; lane < 4; ++lane) {
                    unsigned first = lane * 2;
                    uint64_t rs_word = first < 4 ? cpu->gpr[rs].lo :
                                                    cpu->gpr[rs].hi;
                    uint64_t rt_word = first < 4 ? cpu->gpr[rt].lo :
                                                    cpu->gpr[rt].hi;
                    unsigned shift = (first & 3u) * 16u;
                    int64_t left = (int16_t)(rs_word >> shift);
                    int64_t right = (int16_t)(rs_word >> (shift + 16));
                    int64_t other_left = (int16_t)(rt_word >> shift);
                    int64_t other_right = (int16_t)(rt_word >> (shift + 16));
                    lanes[lane] = (uint32_t)(left * other_left +
                                             right * other_right);
                }
                if (rd) {
                    cpu->gpr[rd].lo = (uint64_t)lanes[0] |
                                      ((uint64_t)lanes[1] << 32);
                    cpu->gpr[rd].hi = (uint64_t)lanes[2] |
                                      ((uint64_t)lanes[3] << 32);
                }
            } else return fail(cpu, pc, word);
        } else if (op == 30) {
            EEValue128 value;
            if (!read_value(cpu->memory, address, &value)) return fail(cpu, pc, word);
            if (rt) cpu->gpr[rt] = value;
        } else if (op == 31) {
            if (!write_value(cpu->memory, address, &cpu->gpr[rt]))
                return fail(cpu, pc, word);
        } else if (op == 32 || op == 36) {
            uint8_t byte;
            if (!read_bytes(cpu->memory, address, &byte, 1)) return fail(cpu, pc, word);
            set64(cpu, rt, op == 32 ? sx32((uint32_t)(int32_t)(int8_t)byte) : byte);
        } else if (op == 33 || op == 37) {
            uint8_t bytes[2];
            if ((address & 1u) || !read_bytes(cpu->memory, address, bytes, 2))
                return fail(cpu, pc, word);
            uint32_t value = bytes[0] | ((uint32_t)bytes[1] << 8);
            set64(cpu, rt, op == 33 ? sx32((uint32_t)(int32_t)(int16_t)value) : value);
        } else if (op == 35 || op == 39) {
            if (!load_u32(cpu->memory, address, &loaded)) return fail(cpu, pc, word);
            set64(cpu, rt, op == 35 ? sx32(loaded) : loaded);
        } else if (op == 40 || op == 41) {
            uint8_t bytes[2];
            if (op == 40) {
                bytes[0] = (uint8_t)y;
                if (!write_bytes(cpu->memory, address, bytes, 1)) return fail(cpu, pc, word);
            } else {
                bytes[0] = (uint8_t)y; bytes[1] = (uint8_t)(y >> 8);
                if ((address & 1u) || !write_bytes(cpu->memory, address, bytes, 2))
                    return fail(cpu, pc, word);
            }
        } else if (op == 43) {
            if (!store_u32(cpu->memory, address, y)) return fail(cpu, pc, word);
        } else if (op == 48 || op == 56) {
            /* LL/SC require an EE reservation mechanism not present here. */
            return fail(cpu, pc, word);
        } else if (op == 49 || op == 57) {
            if (op == 49) {
                if ((address & 3u) || !load_u32(cpu->memory, address, &loaded))
                    return fail(cpu, pc, word);
                cpu->fpr[rt] = loaded;
            } else if ((address & 3u) || !store_u32(cpu->memory, address, cpu->fpr[rt]))
                return fail(cpu, pc, word);
        } else if (op == 55 || op == 63) {
            if (op == 55) {
                uint64_t value;
                if (!read_u64(cpu->memory, address, &value)) return fail(cpu, pc, word);
                set64(cpu, rt, value);
            } else if (!write_u64(cpu->memory, address, cpu->gpr[rt].lo))
                return fail(cpu, pc, word);
        } else return fail(cpu, pc, word);

        cpu->gpr[0] = (EEValue128){0, 0};
        cpu->pc = annul ? following + 4 : following;
        cpu->next_pc = after;
        cpu->delay_slot = (uint8_t)branch;
    }
    return EE_CPU_BUDGET;
}

static int mapped_range(const EEMemory *memory, uint32_t address, uint32_t size) {
    return memory && ee_memory_contains(memory, address, size);
}

int ee_platform_init(EEPlatform *platform, EEMemory *memory) {
    if (!platform || !memory)
        return 0;
    *platform = (EEPlatform){0};
    platform->memory = memory;
    return 1;
}

static int mapped_end(const EEMemory *memory, uint32_t start, uint32_t size,
                      uint32_t *end) {
    if (!memory || !end)
        return 0;
    if (size == UINT32_MAX) {
        for (uint32_t i = 0; i < memory->count; ++i) {
            const EEMemoryRegion *region = &memory->regions[i];
            uint64_t limit = (uint64_t)region->address + region->size;
            if (start >= region->address && (uint64_t)start < limit &&
                limit <= UINT32_MAX + UINT64_C(1)) {
                *end = (uint32_t)limit;
                return *end > start;
            }
        }
        return 0;
    }
    uint64_t limit = (uint64_t)start + size;
    if (!size || limit > UINT32_MAX || !mapped_range(memory, start, size))
        return 0;
    *end = (uint32_t)limit;
    return 1;
}

int ee_platform_syscall(void *context, EECpu *cpu, uint32_t number) {
    EEPlatform *platform = (EEPlatform *)context;
    if (!platform || !cpu || !platform->memory || cpu->memory != platform->memory)
        return -1;
    if (number == 60) {
        uint32_t gp = reg32(cpu, 4), stack = reg32(cpu, 5);
        uint32_t size = reg32(cpu, 6), end;
        uint32_t args = reg32(cpu, 7), root = reg32(cpu, 8);
        if (!size || !mapped_range(platform->memory, stack, size) ||
            (gp && !mapped_range(platform->memory, gp, 1)) ||
            (args && !mapped_range(platform->memory, args, 1)) ||
            (root && !mapped_range(platform->memory, root, 4)))
            return -1;
        end = stack + size;
        if (end < stack || end > UINT32_MAX)
            return -1;
        end &= ~UINT32_C(15);
        if (end <= stack || !mapped_range(platform->memory, end - 1, 1))
            return -1;
        platform->thread_gp = gp;
        platform->thread_stack = stack;
        platform->thread_stack_size = size;
        platform->thread_args = args;
        platform->thread_root = root;
        platform->thread_ready = 1;
        /* Known bootstrap effects are $gp and the returned stack top. The
           syscall API does not establish argument/$ra register side effects. */
        if (gp) set64(cpu, 28, gp);
        set64(cpu, 2, end);
        return 1;
    }
    if (number == 61) {
        uint32_t start = reg32(cpu, 4), size = reg32(cpu, 5), end;
        if (!mapped_end(platform->memory, start, size, &end))
            return -1;
        platform->heap_start = start;
        platform->heap_end = end;
        platform->heap_ready = 1;
        /* PS2SDK declares SetupHeap as void; preserve v0 rather than assigning
           an emulator-specific return value. This records bounds only. */
        return 1;
    }
    return 0;
}
