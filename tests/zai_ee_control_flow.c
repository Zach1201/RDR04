/*
 * tests/zai_ee_control_flow.c
 *
 * Z.ai EE control-flow and execution-state regression suite (RDR04 Phase 0).
 *
 * Synthetic branch, jump, delay-slot, halt, fault, budget and syscall
 * scenarios for native/ee_cpu.c, encoded with the conventions of
 * tests/ee_cpu.c.  The final section runs one guest program three ways (a
 * single large budget, repeated single-instruction budgets, and a sequence of
 * irregular small budgets) and compares the architectural CPU state and
 * guest memory field by field.  Raw structures are never compared: EECpu
 * contains a pointer and padding.
 *
 * Expected values follow MIPS control-flow semantics (branch target relative
 * to the delay slot, link register = branch PC + 8, likely slots annulled only
 * when the branch is not taken).  Deviations found in the reviewed runtime
 * are pinned by default and selected by ZAI_EE_STRICT; see ZAI_EE_CPU_AUDIT.md.
 *
 * No external libraries, no private images, no assertions that vanish under
 * NDEBUG, no undefined behavior in this test code.
 *
 * Exit status: 0 when every check passes, 1 otherwise.
 */
#include "ee_cpu.h"

#include <stdio.h>
#include <string.h>

#ifndef ZAI_EE_STRICT
#define ZAI_EE_STRICT 0
#endif
#define ZAI_PINNED(current, architectural) ((ZAI_EE_STRICT) ? (architectural) : (current))

static unsigned g_checks, g_failures, g_scenarios;

static void record(const char *name, const char *field, const char *expected,
                   const char *actual, int ok) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s] %s: expected %s, actual %s\n", name, field,
                expected, actual);
    }
}

static void check_u64(const char *name, const char *field, uint64_t expected,
                      uint64_t actual) {
    char e[32], a[32];
    snprintf(e, sizeof e, "0x%016llx", (unsigned long long)expected);
    snprintf(a, sizeof a, "0x%016llx", (unsigned long long)actual);
    record(name, field, e, a, expected == actual);
}

static void check_u32(const char *name, const char *field, uint32_t expected,
                      uint32_t actual) {
    char e[24], a[24];
    snprintf(e, sizeof e, "0x%08x", (unsigned)expected);
    snprintf(a, sizeof a, "0x%08x", (unsigned)actual);
    record(name, field, e, a, expected == actual);
}

static void check_bytes(const char *name, const char *field, const void *expected,
                        const void *actual, size_t size) {
    int ok = memcmp(expected, actual, size) == 0;
    ++g_checks;
    if (!ok) {
        const uint8_t *e = expected, *a = actual;
        ++g_failures;
        for (size_t i = 0; i < size; ++i)
            if (e[i] != a[i]) {
                fprintf(stderr, "FAIL [%s] %s: first difference at byte %zu: "
                                "expected 0x%02x, actual 0x%02x\n", name, field, i,
                        (unsigned)e[i], (unsigned)a[i]);
                break;
            }
    }
}

static const char *result_name(EECpuResult result) {
    switch (result) {
    case EE_CPU_BUDGET: return "EE_CPU_BUDGET";
    case EE_CPU_SYSCALL_UNHANDLED: return "EE_CPU_SYSCALL_UNHANDLED";
    case EE_CPU_HALTED: return "EE_CPU_HALTED";
    case EE_CPU_FAULT: return "EE_CPU_FAULT";
    }
    return "unknown result";
}

static void check_result(const char *name, EECpuResult expected,
                         EECpuResult actual) {
    record(name, "result", result_name(expected), result_name(actual),
           expected == actual);
}

#define PRECONDITION(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL [line %d] fixture precondition failed: %s\n", \
                __LINE__, #condition); \
        ++g_failures; \
        ++g_checks; \
        return; \
    } \
} while (0)

/* ----------------------------------------------------------------- encoding */

#define I(op, rs, rt, imm) (((uint32_t)(op) << 26) | ((uint32_t)(rs) << 21) | \
                             ((uint32_t)(rt) << 16) | ((uint32_t)(imm) & 0xffffu))
#define R(rs, rt, rd, sa, fn) (((uint32_t)(rs) << 21) | ((uint32_t)(rt) << 16) | \
                                ((uint32_t)(rd) << 11) | ((uint32_t)(sa) << 6) | \
                                ((uint32_t)(fn)))
#define J(index) ((UINT32_C(2) << 26) | ((uint32_t)(index) & 0x03ffffffu))
#define JAL(index) ((UINT32_C(3) << 26) | ((uint32_t)(index) & 0x03ffffffu))
#define JR(rs) R(rs, 0, 0, 0, 8)
#define JALR(rs, rd) R(rs, 0, rd, 0, 9)
#define BEQ(rs, rt, off) I(4, rs, rt, off)
#define BNE(rs, rt, off) I(5, rs, rt, off)
#define BLEZ(rs, off) I(6, rs, 0, off)
#define BGTZ(rs, off) I(7, rs, 0, off)
#define BEQL(rs, rt, off) I(20, rs, rt, off)
#define BNEL(rs, rt, off) I(21, rs, rt, off)
#define BLTZ(rs, off) I(1, rs, 0, off)
#define BGEZ(rs, off) I(1, rs, 1, off)
#define BLTZAL(rs, off) I(1, rs, 16, off)
#define BGEZAL(rs, off) I(1, rs, 17, off)
#define MFC0(rt, rd) ((UINT32_C(16) << 26) | ((uint32_t)(rt) << 16) | ((uint32_t)(rd) << 11))
#define MTC0(rt, rd) ((UINT32_C(16) << 26) | (UINT32_C(4) << 21) | ((uint32_t)(rt) << 16) | ((uint32_t)(rd) << 11))
#define EI UINT32_C(0x42000038)
#define BC1F(off) ((UINT32_C(17) << 26) | (UINT32_C(8) << 21) | ((uint32_t)(off) & 0xffffu))
#define BC1T(off) (BC1F(off) | (UINT32_C(1) << 16))
#define BC1FL(off) (BC1F(off) | (UINT32_C(2) << 16))
#define BC1TL(off) (BC1F(off) | (UINT32_C(3) << 16))
#define NOP UINT32_C(0)
#define BREAK UINT32_C(13)
#define SYSCALL_WITH_CODE(code) (UINT32_C(12) | ((uint32_t)(code) << 6))
#define BAD UINT32_C(0xffffffff)    /* SPECIAL fn 63: not implemented */
#define AI(rt, imm) I(9, 0, rt, imm) /* addiu rt, zero, imm */
#define ADDIU(rs, rt, imm) I(9, rs, rt, imm)

enum { CODE = 0x1000, CODE_BYTES = 0x200, DATA = 0x2000, DATA_BYTES = 0x100,
       HIGH_CODE = 0x10001000 };
#define CANARY 0xa5u
#define FILL 0x5au
#define T0 8
#define T1 9
#define T2 10
#define T3 11
#define T4 12
#define T5 13
#define T6 14
#define T7 15
#define RA 31

typedef struct {
    uint8_t before_code[16];
    uint8_t code[CODE_BYTES];
    uint8_t between[16];
    uint8_t data[DATA_BYTES];
    uint8_t after_data[16];
    uint8_t before_high[16];
    uint8_t high[16];
    uint8_t after_high[16];
} Fixture;

typedef struct {
    Fixture fixture;
    EEMemoryRegion regions[3];
    EEMemory memory;
    EECpu cpu;
    unsigned region_count;
} Rig;

static void put(uint8_t *code, unsigned index, uint32_t word) {
    code[index * 4] = (uint8_t)word;
    code[index * 4 + 1] = (uint8_t)(word >> 8);
    code[index * 4 + 2] = (uint8_t)(word >> 16);
    code[index * 4 + 3] = (uint8_t)(word >> 24);
}

/* Standard layout: code at CODE (CODE_BYTES) and data at DATA. */
static void rig_init(Rig *r) {
    memset(r, 0, sizeof *r);
    memset(r->fixture.before_code, CANARY, 16);
    memset(r->fixture.between, CANARY, 16);
    memset(r->fixture.after_data, CANARY, 16);
    r->regions[0] = (EEMemoryRegion){CODE, CODE_BYTES, r->fixture.code};
    r->regions[1] = (EEMemoryRegion){DATA, DATA_BYTES, r->fixture.data};
    r->region_count = 2;
    PRECONDITION(ee_memory_init(&r->memory, r->regions, 2));
    PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
}

/* A code page of exactly eight bytes at CODE: one instruction plus one word. */
static void rig_tiny(Rig *r) {
    memset(r, 0, sizeof *r);
    r->regions[0] = (EEMemoryRegion){CODE, 8, r->fixture.code};
    r->region_count = 1;
    PRECONDITION(ee_memory_init(&r->memory, r->regions, 1));
    PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
}

/* Adds a second code page at HIGH_CODE (16 bytes) for region-of-jump tests. */
static void rig_with_high(Rig *r) {
    rig_init(r);
    r->regions[2] = (EEMemoryRegion){HIGH_CODE, 12, r->fixture.high};
    PRECONDITION(ee_memory_init(&r->memory, r->regions, 3));
    r->region_count = 3;
}

/* Loads words[] at CODE, optionally followed by BREAK, and resets the CPU. */
static void rig_load(Rig *r, const uint32_t *words, unsigned count, int append_break) {
    unsigned i;
    memset(r->fixture.code, 0, sizeof r->fixture.code);
    memset(r->fixture.data, FILL, sizeof r->fixture.data);
    for (i = 0; i < count && i < CODE_BYTES / 4; ++i)
        put(r->fixture.code, i, words[i]);
    if (append_break)
        put(r->fixture.code, i, BREAK);
    PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
}

static void check_canaries(Rig *r, const char *name) {
    const Fixture *f = &r->fixture;
    int ok = 1;
    for (unsigned i = 0; i < 16; ++i)
        ok = ok && f->before_code[i] == CANARY && f->between[i] == CANARY &&
             f->after_data[i] == CANARY;
    record(name, "region canaries", "intact", ok ? "intact" : "modified", ok);
}

static uint32_t reg32(const EECpu *cpu, unsigned reg) {
    return (uint32_t)cpu->gpr[reg].lo;
}

static void check_reg32(const EECpu *cpu, unsigned reg, uint32_t expected, const char *name) {
    char field[32];
    snprintf(field, sizeof field, "gpr[%u]", reg);
    check_u32(name, field, expected, reg32(cpu, reg));
}

/* ------------------------------------------------------------- snapshots */

typedef struct {
    EEValue128 gpr[32];
    uint64_t hi, lo, hi1, lo1;
    uint32_t pc, next_pc, instruction, fault_pc, syscall_number;
    uint32_t steps, instruction_limit, sa_control;
    uint32_t fpr[32], fcr31, fpu_acc, cop0[32];
    uint8_t delay_slot, halted, faulted;
} Snapshot;

/* Copies every architectural field of EECpu.  The memory pointer and the
   syscall callback are host handles and are deliberately excluded. */
static void snapshot(Snapshot *s, const EECpu *cpu) {
    static const Snapshot zero;
    *s = zero;
    for (unsigned i = 0; i < 32; ++i)
        s->gpr[i] = cpu->gpr[i];
    s->hi = cpu->hi; s->lo = cpu->lo; s->hi1 = cpu->hi1; s->lo1 = cpu->lo1;
    s->pc = cpu->pc; s->next_pc = cpu->next_pc; s->instruction = cpu->instruction;
    s->fault_pc = cpu->fault_pc; s->syscall_number = cpu->syscall_number;
    s->steps = cpu->steps; s->instruction_limit = cpu->instruction_limit;
    s->sa_control = cpu->sa_control;
    for (unsigned i = 0; i < 32; ++i) {
        s->fpr[i] = cpu->fpr[i];
        s->cop0[i] = cpu->cop0[i];
    }
    s->fcr31 = cpu->fcr31; s->fpu_acc = cpu->fpu_acc;
    s->delay_slot = cpu->delay_slot; s->halted = cpu->halted; s->faulted = cpu->faulted;
}

static void compare_snapshots(const Snapshot *a, const Snapshot *b, const char *name) {
    char field[48];
    for (unsigned i = 0; i < 32; ++i) {
        snprintf(field, sizeof field, "gpr[%u].lo", i);
        check_u64(name, field, a->gpr[i].lo, b->gpr[i].lo);
        snprintf(field, sizeof field, "gpr[%u].hi", i);
        check_u64(name, field, a->gpr[i].hi, b->gpr[i].hi);
    }
    check_u64(name, "hi", a->hi, b->hi);
    check_u64(name, "lo", a->lo, b->lo);
    check_u64(name, "hi1", a->hi1, b->hi1);
    check_u64(name, "lo1", a->lo1, b->lo1);
    check_u32(name, "pc", a->pc, b->pc);
    check_u32(name, "next_pc", a->next_pc, b->next_pc);
    check_u32(name, "instruction", a->instruction, b->instruction);
    check_u32(name, "fault_pc", a->fault_pc, b->fault_pc);
    check_u32(name, "syscall_number", a->syscall_number, b->syscall_number);
    check_u32(name, "steps", a->steps, b->steps);
    check_u32(name, "instruction_limit", a->instruction_limit, b->instruction_limit);
    check_u32(name, "sa_control", a->sa_control, b->sa_control);
    check_u32(name, "fcr31", a->fcr31, b->fcr31);
    check_u32(name, "fpu_acc", a->fpu_acc, b->fpu_acc);
    for (unsigned i = 0; i < 32; ++i) {
        snprintf(field, sizeof field, "fpr[%u]", i);
        check_u32(name, field, a->fpr[i], b->fpr[i]);
        snprintf(field, sizeof field, "cop0[%u]", i);
        check_u32(name, field, a->cop0[i], b->cop0[i]);
    }
    check_u32(name, "delay_slot", a->delay_slot, b->delay_slot);
    check_u32(name, "halted", a->halted, b->halted);
    check_u32(name, "faulted", a->faulted, b->faulted);
}

/* Syscall callback helpers shared by several scenarios. */
typedef struct {
    unsigned calls;
    uint32_t last_number;
    EECpu *last_cpu;
    void *last_context;
    int reply;
} Callback;

static int counting_callback(void *context, EECpu *cpu, uint32_t number) {
    Callback *callback = context;
    ++callback->calls;
    callback->last_number = number;
    callback->last_cpu = cpu;
    callback->last_context = context;
    return callback->reply;
}


/* -------------------------------------------------------------- branches */

/* Standard branch layout (word indices):
     0: addiu $t0,zero,t0      1: addiu $t1,zero,t1
     2: branch +2  -> target   3: addiu $t2,zero,7   (delay slot)
     4: addiu $t3,zero,8       5: addiu $t4,zero,9   (target)
     6: break
   taken          : $t2 = 7, $t3 = 0, $t4 = 9, 6 instructions
   not taken      : $t2 = 7, $t3 = 8, $t4 = 9, 7 instructions
   not taken+likely: $t2 = 0, $t3 = 8, $t4 = 9, 6 instructions (slot annulled) */
static void branch_case(Rig *r, const char *name, uint32_t branch, uint32_t t0,
                        uint32_t t1, int taken, int likely) {
    const uint32_t program[6] = {AI(T0, t0), AI(T1, t1), branch, AI(T2, 7), AI(T3, 8), AI(T4, 9)};
    uint32_t slot = taken ? 7 : likely ? 0 : 7;
    uint32_t steps = (taken || likely) ? 6u : 7u;

    ++g_scenarios;
    rig_load(r, program, 6, 1);
    check_result(name, EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
    check_reg32(&r->cpu, T2, slot, name);
    check_reg32(&r->cpu, T3, taken ? 0 : 8, name);
    check_reg32(&r->cpu, T4, 9, name);
    check_u32(name, "steps", steps, r->cpu.steps);
    check_u32(name, "pc", CODE + 6 * 4, r->cpu.pc);
    check_u32(name, "delay_slot", 0, r->cpu.delay_slot);
    check_canaries(r, name);
}

static void section_branches(Rig *r) {
    branch_case(r, "beq_taken_forward", BEQ(T0, T1, 2), 5, 5, 1, 0);
    branch_case(r, "beq_not_taken", BEQ(T0, T1, 2), 5, 6, 0, 0);
    branch_case(r, "bne_taken", BNE(T0, T1, 2), 5, 6, 1, 0);
    branch_case(r, "bne_not_taken", BNE(T0, T1, 2), 7, 7, 0, 0);
    branch_case(r, "blez_taken_on_zero", BLEZ(T0, 2), 0, 0, 1, 0);
    branch_case(r, "blez_taken_on_negative", BLEZ(T0, 2), 0xffff, 0, 1, 0);
    branch_case(r, "blez_not_taken_on_positive", BLEZ(T0, 2), 1, 0, 0, 0);
    branch_case(r, "bgtz_taken_on_positive", BGTZ(T0, 2), 1, 0, 1, 0);
    branch_case(r, "bgtz_not_taken_on_zero", BGTZ(T0, 2), 0, 0, 0, 0);
    branch_case(r, "bgtz_not_taken_on_negative", BGTZ(T0, 2), 0xffff, 0, 0, 0);
    branch_case(r, "bltz_taken_on_negative", BLTZ(T0, 2), 0xffff, 0, 1, 0);
    branch_case(r, "bltz_not_taken_on_zero", BLTZ(T0, 2), 0, 0, 0, 0);
    branch_case(r, "bgez_taken_on_zero", BGEZ(T0, 2), 0, 0, 1, 0);
    branch_case(r, "bgez_not_taken_on_negative", BGEZ(T0, 2), 0xffff, 0, 0, 0);
    branch_case(r, "beql_taken_executes_slot", BEQL(T0, T1, 2), 3, 3, 1, 1);
    branch_case(r, "beql_not_taken_annuls_slot", BEQL(T0, T1, 2), 3, 4, 0, 1);
    branch_case(r, "bnel_taken_executes_slot", BNEL(T0, T1, 2), 3, 4, 1, 1);
    branch_case(r, "bnel_not_taken_annuls_slot", BNEL(T0, T1, 2), 3, 3, 0, 1);
    /* The offset is relative to the delay slot: offset 0 targets the slot's
       own address, so the slot word executes twice before the fall-through. */
    {
        const uint32_t program[6] = {AI(T0, 3), AI(T1, 3), BEQ(T0, T1, 0), ADDIU(T2, T2, 1), AI(T3, 8), AI(T4, 9)};
        ++g_scenarios;
        rig_load(r, program, 6, 1);
        check_result("beq_offset_zero_targets_slot_address", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, 2, "beq_offset_zero_targets_slot_address");
        check_reg32(&r->cpu, T3, 8, "beq_offset_zero_targets_slot_address");
        check_reg32(&r->cpu, T4, 9, "beq_offset_zero_targets_slot_address");
        check_u32("beq_offset_zero_targets_slot_address", "steps", 8, r->cpu.steps);
        check_canaries(r, "beq_offset_zero_targets_slot_address");
    }
    branch_case(r, "blez_ignores_rt_field", BLEZ(T0, 2) | (UINT32_C(5) << 16), 0, 0, 1, 0);

    /* Backward branch: a three-iteration countdown loop.
       0: addiu $t0,zero,3   1: addiu $t0,$t0,-1   2: bne $t0,zero,-2 (-> 1)
       3: addiu $t4,$t4,1   4: break                     */
    {
        const uint32_t program[5] = {AI(T0, 3), ADDIU(T0, T0, 0xffff), BNE(T0, 0, 0xfffe),
                                     ADDIU(T4, T4, 1), BREAK};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        check_result("bne_backward_loop_three_iterations", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T0, 0, "bne_backward_loop_three_iterations");
        check_reg32(&r->cpu, T4, 3, "bne_backward_loop_three_iterations");
        check_u32("bne_backward_loop_three_iterations", "steps", 11, r->cpu.steps);
        check_u32("bne_backward_loop_three_iterations", "pc", CODE + 4 * 4, r->cpu.pc);
        check_canaries(r, "bne_backward_loop_three_iterations");
    }

    /* Branch target arithmetic wraps within 32 bits without faulting: a
       negative offset from CODE lands below the code region; the delay slot
       runs and the fetch at the target then faults. */
    {
        const uint32_t program[3] = {BEQ(T0, T0, 0xfff0), AI(T2, 7), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("beq_backward_out_of_region_faults_at_fetch", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, 7, "beq_backward_out_of_region_faults_at_fetch");
        check_u32("beq_backward_out_of_region_faults_at_fetch", "fault_pc", CODE + 4 - 64, r->cpu.fault_pc);
        check_u32("beq_backward_out_of_region_faults_at_fetch", "pc", CODE + 4 - 64, r->cpu.pc);
        check_u32("beq_backward_out_of_region_faults_at_fetch", "instruction", 0, r->cpu.instruction);
        check_u32("beq_backward_out_of_region_faults_at_fetch", "steps", 2, r->cpu.steps);
        check_canaries(r, "beq_backward_out_of_region_faults_at_fetch");
    }
}

/* ------------------------------------------------------------ link branches */

/* Link-branch layout:
     0: addiu $t0,zero,t0     1: branch-and-link +2 (-> 4)   $ra := PC + 8 = CODE + 12
     2: addiu $t1,zero,7      3: addiu $t2,zero,8 (skipped when taken)
     4: addiu $t3,zero,9      5: break */
static void link_branch_case(Rig *r, const char *name, uint32_t branch, uint32_t t0,
                             int taken) {
    const uint32_t program[6] = {AI(T0, t0), branch, AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};

    ++g_scenarios;
    rig_load(r, program, 6, 0);
    check_result(name, EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
    check_reg32(&r->cpu, T1, 7, name);
    check_reg32(&r->cpu, T2, taken ? 0 : 8, name);
    check_reg32(&r->cpu, T3, 9, name);
    check_u32(name, "steps", taken ? 5u : 6u, r->cpu.steps);
    check_canaries(r, name);
}

static void section_link_branches(Rig *r) {
    link_branch_case(r, "bltzal_taken_links_pc_plus_8", BLTZAL(T0, 2), 0xffff, 1);
    check_reg32(&r->cpu, RA, CODE + 12, "bltzal_taken_links_pc_plus_8");
    link_branch_case(r, "bgezal_taken_on_zero_links", BGEZAL(T0, 2), 0, 1);
    check_reg32(&r->cpu, RA, CODE + 12, "bgezal_taken_on_zero_links");

    /* CHARACTERIZATION (audit finding PD-02): MIPS BLTZAL/BGEZAL write the
       link register whether or not the branch is taken; the reviewed runtime
       links only when taken.  $ra starts at a sentinel so both behaviours are
       distinguishable. */
    link_branch_case(r, "characterized_pd02_bltzal_not_taken_link", BLTZAL(T0, 2), 1, 0);
    check_reg32(&r->cpu, RA, ZAI_PINNED(0, CODE + 12), "characterized_pd02_bltzal_not_taken_link");
    link_branch_case(r, "characterized_pd02_bgezal_not_taken_link", BGEZAL(T0, 2), 0xffff, 0);
    check_reg32(&r->cpu, RA, ZAI_PINNED(0, CODE + 12), "characterized_pd02_bgezal_not_taken_link");

    /* bgezal $zero taken; the callee returns with jr $ra to the caller's
       instruction after the delay slot.
         0: bgezal $zero,+3 (-> 4)   1: addiu $t1,zero,7   2: addiu $t2,zero,8
         3: break                    4: addiu $t3,zero,9   5: jr $ra
         6: addiu $t4,zero,10        7: addiu $t5,zero,11 (skipped) */
    {
        const uint32_t program[8] = {BGEZAL(0, 3), AI(T1, 7), AI(T2, 8), BREAK,
                                     AI(T3, 9), JR(RA), AI(T4, 10), AI(T5, 11)};
        ++g_scenarios;
        rig_load(r, program, 8, 0);
        check_result("bgezal_then_jr_ra_returns_to_pc_plus_8", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_reg32(&r->cpu, T2, 8, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_reg32(&r->cpu, T3, 9, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_reg32(&r->cpu, T4, 10, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_reg32(&r->cpu, T5, 0, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_reg32(&r->cpu, RA, CODE + 8, "bgezal_then_jr_ra_returns_to_pc_plus_8");
        check_u32("bgezal_then_jr_ra_returns_to_pc_plus_8", "steps", 7, r->cpu.steps);
        check_canaries(r, "bgezal_then_jr_ra_returns_to_pc_plus_8");
    }
}

/* ---------------------------------------------------------------- jumps */

static void section_jumps(Rig *r) {
    /* 0: addiu $t0,1   1: j -> 4   2: addiu $t1,7   3: addiu $t2,8 (skipped)
       4: addiu $t3,9   5: break */
    {
        const uint32_t program[6] = {AI(T0, 1), J((CODE + 16) / 4), AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("j_forward_executes_slot", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "j_forward_executes_slot");
        check_reg32(&r->cpu, T2, 0, "j_forward_executes_slot");
        check_reg32(&r->cpu, T3, 9, "j_forward_executes_slot");
        check_reg32(&r->cpu, RA, 0, "j_forward_executes_slot");
        check_u32("j_forward_executes_slot", "steps", 5, r->cpu.steps);
        check_canaries(r, "j_forward_executes_slot");
    }
    /* jal: $ra = jal PC + 8 (the word after the delay slot). */
    {
        const uint32_t program[6] = {JAL((CODE + 12) / 4), AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK, 0};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        check_result("jal_links_pc_plus_8", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, RA, CODE + 8, "jal_links_pc_plus_8");
        check_reg32(&r->cpu, T1, 7, "jal_links_pc_plus_8");
        check_reg32(&r->cpu, T2, 0, "jal_links_pc_plus_8");
        check_reg32(&r->cpu, T3, 9, "jal_links_pc_plus_8");
        check_canaries(r, "jal_links_pc_plus_8");
    }
    /* jal, callee, jr $ra back to the word after the caller's delay slot.
       0: jal -> 4     1: addiu $t1,7     2: addiu $t2,8   3: break
       4: addiu $t3,9  5: jr $ra          6: addiu $t4,10  7: addiu $t5,11 (skipped) */
    {
        const uint32_t program[8] = {JAL((CODE + 16) / 4), AI(T1, 7), AI(T2, 8), BREAK,
                                     AI(T3, 9), JR(RA), AI(T4, 10), AI(T5, 11)};
        ++g_scenarios;
        rig_load(r, program, 8, 0);
        check_result("jal_then_jr_ra_round_trip", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "jal_then_jr_ra_round_trip");
        check_reg32(&r->cpu, T2, 8, "jal_then_jr_ra_round_trip");
        check_reg32(&r->cpu, T3, 9, "jal_then_jr_ra_round_trip");
        check_reg32(&r->cpu, T4, 10, "jal_then_jr_ra_round_trip");
        check_reg32(&r->cpu, T5, 0, "jal_then_jr_ra_round_trip");
        check_reg32(&r->cpu, RA, CODE + 8, "jal_then_jr_ra_round_trip");
        check_u32("jal_then_jr_ra_round_trip", "steps", 7, r->cpu.steps);
        check_canaries(r, "jal_then_jr_ra_round_trip");
    }
    /* The J target keeps the delay-slot address's upper nibble: the same
       encoding at CODE targets CODE + 12; from the 12-byte high page the
       identical word targets HIGH_CODE + 12, just past that page. */
    {
        const uint32_t low[3] = {AI(T0, 1), J(((CODE + 12) / 4) & 0x03ffffffu), AI(T1, 7)};
        const uint32_t high[2] = {J(((CODE + 12) / 4) & 0x03ffffffu), AI(T2, 8)};
        ++g_scenarios;
        rig_with_high(r);
        put(r->fixture.code, 0, low[0]);
        put(r->fixture.code, 1, low[1]);
        put(r->fixture.code, 2, low[2]);
        put(r->fixture.code, 3, AI(T3, 9));
        put(r->fixture.code, 4, BREAK);
        put(r->fixture.high, 0, high[0]);
        put(r->fixture.high, 1, high[1]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
        check_result("j_target_keeps_delay_slot_region", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T0, 1, "j_target_keeps_delay_slot_region");
        check_reg32(&r->cpu, T1, 7, "j_target_keeps_delay_slot_region");
        check_reg32(&r->cpu, T2, 0, "j_target_keeps_delay_slot_region");
        check_reg32(&r->cpu, T3, 9, "j_target_keeps_delay_slot_region");
        check_u32("j_target_keeps_delay_slot_region", "steps", 5, r->cpu.steps);
        put(r->fixture.high, 0, high[0]);
        put(r->fixture.high, 1, high[1]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, HIGH_CODE, NULL, NULL));
        check_result("j_from_high_page_stays_in_high_page", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, 8, "j_from_high_page_stays_in_high_page");
        check_u32("j_from_high_page_stays_in_high_page", "fault_pc", HIGH_CODE + 12, r->cpu.fault_pc);
        check_u32("j_from_high_page_stays_in_high_page", "steps", 2, r->cpu.steps);
    }
    /* Register-indirect jumps. */
    {
        /* jalr $t3, $t0: $t3 = PC + 8; target read before the link write. */
        const uint32_t program[6] = {AI(T0, CODE + 16), JALR(T0, T3), AI(T1, 7), AI(T2, 8), AI(T4, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("jalr_links_into_rd", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T3, CODE + 12, "jalr_links_into_rd");
        check_reg32(&r->cpu, T1, 7, "jalr_links_into_rd");
        check_reg32(&r->cpu, T2, 0, "jalr_links_into_rd");
        check_reg32(&r->cpu, T4, 9, "jalr_links_into_rd");
        check_reg32(&r->cpu, RA, 0, "jalr_links_into_rd");
        check_canaries(r, "jalr_links_into_rd");
    }
    {
        /* jalr $zero, $t0 jumps but writes no link register. */
        const uint32_t program[6] = {AI(T0, CODE + 16), JALR(T0, 0), AI(T1, 7), AI(T2, 8), AI(T4, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("jalr_rd_zero_does_not_link", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, 0, 0, "jalr_rd_zero_does_not_link");
        check_reg32(&r->cpu, RA, 0, "jalr_rd_zero_does_not_link");
        check_reg32(&r->cpu, T1, 7, "jalr_rd_zero_does_not_link");
        check_reg32(&r->cpu, T4, 9, "jalr_rd_zero_does_not_link");
        check_canaries(r, "jalr_rd_zero_does_not_link");
    }
    {
        /* jalr $t0, $t0: the target comes from the old $t0, then $t0 = PC + 8. */
        const uint32_t program[6] = {AI(T0, CODE + 16), JALR(T0, T0), AI(T1, 7), AI(T2, 8), AI(T4, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("jalr_rd_equals_rs_uses_old_target", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T0, CODE + 12, "jalr_rd_equals_rs_uses_old_target");
        check_reg32(&r->cpu, T1, 7, "jalr_rd_equals_rs_uses_old_target");
        check_reg32(&r->cpu, T2, 0, "jalr_rd_equals_rs_uses_old_target");
        check_reg32(&r->cpu, T4, 9, "jalr_rd_equals_rs_uses_old_target");
        check_canaries(r, "jalr_rd_equals_rs_uses_old_target");
    }
    {
        /* The delay slot of jr runs before the target instruction observes
           memory: the slot stores, the target loads. */
        const uint32_t program[6] = {AI(T0, CODE + 16), AI(T1, DATA), JR(T0),
                                     I(43, T1, T1, 0), I(35, T1, T2, 0), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("jr_delay_slot_store_precedes_target_load", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, DATA, "jr_delay_slot_store_precedes_target_load");
        {
            uint8_t expected[DATA_BYTES];
            memset(expected, FILL, sizeof expected);
            put(expected, 0, DATA);
            check_bytes("jr_delay_slot_store_precedes_target_load", "data", expected, r->fixture.data, DATA_BYTES);
        }
        check_canaries(r, "jr_delay_slot_store_precedes_target_load");
    }
    {
        /* jr to a misaligned address: the slot executes, then the fetch faults. */
        const uint32_t program[4] = {AI(T0, CODE + 10), JR(T0), AI(T1, 7), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("jr_to_misaligned_address_faults_at_fetch", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "jr_to_misaligned_address_faults_at_fetch");
        check_u32("jr_to_misaligned_address_faults_at_fetch", "fault_pc", CODE + 10, r->cpu.fault_pc);
        check_u32("jr_to_misaligned_address_faults_at_fetch", "pc", CODE + 10, r->cpu.pc);
        check_u32("jr_to_misaligned_address_faults_at_fetch", "instruction", 0, r->cpu.instruction);
        check_u32("jr_to_misaligned_address_faults_at_fetch", "steps", 3, r->cpu.steps);
        check_u32("jr_to_misaligned_address_faults_at_fetch", "delay_slot", 0, r->cpu.delay_slot);
        check_canaries(r, "jr_to_misaligned_address_faults_at_fetch");
    }
    {
        const uint32_t program[4] = {AI(T0, 0x3000), JR(T0), AI(T1, 7), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("jr_to_unmapped_address_faults_at_fetch", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "jr_to_unmapped_address_faults_at_fetch");
        check_u32("jr_to_unmapped_address_faults_at_fetch", "fault_pc", 0x3000, r->cpu.fault_pc);
        check_u32("jr_to_unmapped_address_faults_at_fetch", "instruction", 0, r->cpu.instruction);
        check_u32("jr_to_unmapped_address_faults_at_fetch", "steps", 3, r->cpu.steps);
        check_canaries(r, "jr_to_unmapped_address_faults_at_fetch");
    }
}


/* ------------------------------------------------------- delay-slot rules */

/* idx0: taken branch (target = slot + 32)   idx1: word in the delay slot
   idx2: break.  The slot word must fault at idx1 with the branch target
   still recorded in next_pc, and the fault must be sticky. */
static void slot_fault_case(Rig *r, const char *name, uint32_t branch,
                            uint32_t slot_word) {
    const uint32_t program[3] = {branch, slot_word, BREAK};

    ++g_scenarios;
    rig_load(r, program, 3, 0);
    check_result(name, EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
    check_u32(name, "fault_pc", CODE + 4, r->cpu.fault_pc);
    check_u32(name, "pc", CODE + 4, r->cpu.pc);
    check_u32(name, "instruction", slot_word, r->cpu.instruction);
    check_u32(name, "next_pc", CODE + 4 + 32, r->cpu.next_pc);
    check_u32(name, "delay_slot", 1, r->cpu.delay_slot);
    check_u32(name, "steps", 2, r->cpu.steps);
    check_u32(name, "faulted", 1, r->cpu.faulted);
    check_u32(name, "halted", 0, r->cpu.halted);
    {
        Snapshot before, after;
        snapshot(&before, &r->cpu);
        check_result(name, EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        snapshot(&after, &r->cpu);
        compare_snapshots(&before, &after, name);
    }
    check_canaries(r, name);
}

static void section_delay_slots(Rig *r) {
    const uint32_t far = 8;   /* target = slot address + 32 */
    slot_fault_case(r, "beq_in_delay_slot_faults", BEQ(T0, T0, far), BEQ(T0, T0, 1));
    slot_fault_case(r, "bne_in_delay_slot_faults", BEQ(T0, T0, far), BNE(T0, T1, 1));
    slot_fault_case(r, "blez_in_delay_slot_faults", BEQ(T0, T0, far), BLEZ(T0, 1));
    slot_fault_case(r, "bltzal_in_delay_slot_faults", BEQ(T0, T0, far), BLTZAL(T0, 1));
    slot_fault_case(r, "j_in_delay_slot_faults", BEQ(T0, T0, far), J(0));
    slot_fault_case(r, "jal_in_delay_slot_faults", BEQ(T0, T0, far), JAL(0));
    slot_fault_case(r, "jr_in_delay_slot_faults", BEQ(T0, T0, far), JR(T0));
    slot_fault_case(r, "jalr_in_delay_slot_faults", BEQ(T0, T0, far), JALR(T0, T3));
    slot_fault_case(r, "bc1t_in_delay_slot_faults", BEQ(T0, T0, far), BC1T(1));

    /* A syscall in a delay slot faults before the callback is invoked. */
    {
        Callback callback = {0, 0, NULL, NULL, 1};
        const uint32_t program[3] = {BEQ(T0, T0, far), SYSCALL_WITH_CODE(5), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, counting_callback, &callback));
        check_result("syscall_in_delay_slot_faults_before_callback", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_in_delay_slot_faults_before_callback", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("syscall_in_delay_slot_faults_before_callback", "instruction", SYSCALL_WITH_CODE(5), r->cpu.instruction);
        check_u32("syscall_in_delay_slot_faults_before_callback", "syscall_number", 5, r->cpu.syscall_number);
        check_u32("syscall_in_delay_slot_faults_before_callback", "callback calls", 0, callback.calls);
        check_canaries(r, "syscall_in_delay_slot_faults_before_callback");
    }
    /* An untaken branch still has a delay slot: a branch there faults. */
    {
        const uint32_t program[3] = {BNE(T0, T1, far), BEQ(T0, T0, 1), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("branch_in_slot_of_untaken_branch_faults", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("branch_in_slot_of_untaken_branch_faults", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("branch_in_slot_of_untaken_branch_faults", "steps", 2, r->cpu.steps);
        check_canaries(r, "branch_in_slot_of_untaken_branch_faults");
    }
    /* After an annulled likely slot the next word is not a delay slot, so a
       branch there is legal and taken.  BEQL is not taken because $t0 != $t1.
         0: addiu $t0,zero,1           1: beql $t0,$t1,+3 (not taken)
         2: addiu $t2,zero,8 (annulled) 3: beq $t0,$t0,+2 (-> 6)
         4: addiu $t1,zero,7 (slot)    5: addiu $t3,zero,9 (skipped)
         6: addiu $t4,zero,10          7: break */
    {
        const uint32_t program[8] = {AI(T0, 1), BEQL(T0, T1, 3), AI(T2, 8), BEQ(T0, T0, 2), AI(T1, 7), AI(T3, 9), AI(T4, 10), BREAK};
        ++g_scenarios;
        rig_load(r, program, 8, 0);
        check_result("branch_after_annulled_likely_slot_is_legal", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "branch_after_annulled_likely_slot_is_legal");
        check_reg32(&r->cpu, T2, 0, "branch_after_annulled_likely_slot_is_legal");
        check_reg32(&r->cpu, T3, 0, "branch_after_annulled_likely_slot_is_legal");
        check_reg32(&r->cpu, T4, 10, "branch_after_annulled_likely_slot_is_legal");
        check_u32("branch_after_annulled_likely_slot_is_legal", "steps", 6, r->cpu.steps);
        check_canaries(r, "branch_after_annulled_likely_slot_is_legal");
    }
    /* CHARACTERIZATION (audit finding CD-02): MTSAB/MTSAH are not branches
       and are legal in a delay slot on the R5900; the runtime rejects them
       there because the REGIMM decode applies the branch-in-slot check to
       every rt code. */
    {
        const uint32_t program[5] = {BEQ(T0, T0, 2), I(1, 0, 24, 0), AI(T2, 8), AI(T3, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        r->cpu.sa_control = UINT32_C(0xffffffff);
        if (ZAI_EE_STRICT) {
            check_result("characterized_cd02_mtsab_in_delay_slot", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
            check_reg32(&r->cpu, T2, 0, "characterized_cd02_mtsab_in_delay_slot");
            check_reg32(&r->cpu, T3, 9, "characterized_cd02_mtsab_in_delay_slot");
            check_u32("characterized_cd02_mtsab_in_delay_slot", "sa_control", 0, r->cpu.sa_control);
            /* Taken BEQ executes words 0, 1 (slot), 3 (target) and 4 (BREAK). */
            check_u32("characterized_cd02_mtsab_in_delay_slot", "steps", 4, r->cpu.steps);
        } else {
            check_result("characterized_cd02_mtsab_in_delay_slot", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
            check_u32("characterized_cd02_mtsab_in_delay_slot", "fault_pc", CODE + 4, r->cpu.fault_pc);
            /* The runtime clears sa_control before it rejects the slot word:
               a faulting instruction that has already retired a write. */
            check_u32("characterized_cd02_mtsab_in_delay_slot", "sa_control", 0, r->cpu.sa_control);
        }
        check_canaries(r, "characterized_cd02_mtsab_in_delay_slot");
    }
}

/* --------------------------------------------- halt, fault, budget, limits */

static void section_execution_state(Rig *r) {
    Snapshot before, after;

    /* BREAK halts with PC on the BREAK word; later calls change nothing. */
    {
        const uint32_t program[3] = {AI(T0, 1), BREAK, AI(T0, 2)};
        unsigned i;
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("break_halts_and_preserves_pc", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T0, 1, "break_halts_and_preserves_pc");
        check_u32("break_halts_and_preserves_pc", "pc", CODE + 4, r->cpu.pc);
        check_u32("break_halts_and_preserves_pc", "next_pc", CODE + 8, r->cpu.next_pc);
        check_u32("break_halts_and_preserves_pc", "steps", 2, r->cpu.steps);
        check_u32("break_halts_and_preserves_pc", "halted", 1, r->cpu.halted);
        check_u32("break_halts_and_preserves_pc", "faulted", 0, r->cpu.faulted);
        check_u32("break_halts_and_preserves_pc", "instruction", BREAK, r->cpu.instruction);
        snapshot(&before, &r->cpu);
        for (i = 0; i < 3; ++i)
            check_result("repeated_calls_after_halt", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        snapshot(&after, &r->cpu);
        compare_snapshots(&before, &after, "repeated_calls_after_halt");
        ++g_scenarios;
        check_canaries(r, "repeated_calls_after_halt");
    }
    /* BREAK in a delay slot: the slot address is kept with the pending
       target still in next_pc. */
    {
        const uint32_t program[6] = {BEQ(T0, T0, 4), BREAK, AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 6, 0);
        check_result("break_in_delay_slot_halts_there", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("break_in_delay_slot_halts_there", "pc", CODE + 4, r->cpu.pc);
        check_u32("break_in_delay_slot_halts_there", "next_pc", CODE + 4 + 16, r->cpu.next_pc);
        check_u32("break_in_delay_slot_halts_there", "delay_slot", 1, r->cpu.delay_slot);
        check_u32("break_in_delay_slot_halts_there", "steps", 2, r->cpu.steps);
        check_reg32(&r->cpu, T1, 0, "break_in_delay_slot_halts_there");
        check_result("break_in_delay_slot_halts_there", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("break_in_delay_slot_halts_there", "steps after recall", 2, r->cpu.steps);
        check_canaries(r, "break_in_delay_slot_halts_there");
    }
    /* An unsupported instruction faults with its PC and word and retires
       nothing; the fault is sticky across calls. */
    {
        const uint32_t program[3] = {AI(T0, 5), BAD, AI(T0, 6)};
        unsigned i;
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("unsupported_instruction_faults_without_side_effects", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T0, 5, "unsupported_instruction_faults_without_side_effects");
        check_u32("unsupported_instruction_faults_without_side_effects", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("unsupported_instruction_faults_without_side_effects", "pc", CODE + 4, r->cpu.pc);
        check_u32("unsupported_instruction_faults_without_side_effects", "instruction", BAD, r->cpu.instruction);
        check_u32("unsupported_instruction_faults_without_side_effects", "steps", 2, r->cpu.steps);
        check_u32("unsupported_instruction_faults_without_side_effects", "halted", 0, r->cpu.halted);
        snapshot(&before, &r->cpu);
        for (i = 0; i < 3; ++i)
            check_result("repeated_calls_after_fault", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        snapshot(&after, &r->cpu);
        compare_snapshots(&before, &after, "repeated_calls_after_fault");
        ++g_scenarios;
        check_canaries(r, "repeated_calls_after_fault");
    }
    /* 0x00000040 is SLL $0,$0,1: a plain NOP that executes normally. */
    {
        const uint32_t program[2] = {UINT32_C(0x00000040), BREAK};
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        check_result("word_0x00000040_is_a_nop", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("word_0x00000040_is_a_nop", "steps", 2, r->cpu.steps);
    }
    /* SPECIAL function 1 is reserved and must fault. */
    {
        const uint32_t program[2] = {UINT32_C(0x00000001), BREAK};
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        check_result("word_0x00000001_faults", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("word_0x00000001_faults", "instruction", UINT32_C(0x00000001), r->cpu.instruction);
        check_u32("word_0x00000001_faults", "steps", 1, r->cpu.steps);
    }
    /* A fault in a delay slot preserves the slot address and pending target. */
    {
        const uint32_t program[4] = {BEQ(T0, T0, 4), BAD, AI(T1, 7), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("faulting_address_preserved_in_delay_slot", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("faulting_address_preserved_in_delay_slot", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("faulting_address_preserved_in_delay_slot", "pc", CODE + 4, r->cpu.pc);
        check_u32("faulting_address_preserved_in_delay_slot", "next_pc", CODE + 4 + 16, r->cpu.next_pc);
        check_u32("faulting_address_preserved_in_delay_slot", "delay_slot", 1, r->cpu.delay_slot);
        check_reg32(&r->cpu, T1, 0, "faulting_address_preserved_in_delay_slot");
        check_canaries(r, "faulting_address_preserved_in_delay_slot");
    }
    /* Zero budget: nothing executes and every architectural field is kept. */
    {
        const uint32_t program[3] = {AI(T0, 1), AI(T1, 2), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("zero_budget_preserves_state", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 0));
        check_u32("zero_budget_preserves_state", "steps", 0, r->cpu.steps);
        check_result("zero_budget_preserves_state", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1));
        check_u32("zero_budget_preserves_state", "steps after one", 1, r->cpu.steps);
        check_u32("zero_budget_preserves_state", "pc after one", CODE + 4, r->cpu.pc);
        snapshot(&before, &r->cpu);
        check_result("zero_budget_preserves_state", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 0));
        snapshot(&after, &r->cpu);
        compare_snapshots(&before, &after, "zero_budget_preserves_state");
    }
    /* Budget exhausted exactly at a branch: the slot has not run, the target
       is pending in next_pc, and the next call resumes inside the slot. */
    {
        const uint32_t program[5] = {BEQ(T0, T0, 2), AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        check_result("budget_ends_at_branch_resumes_in_slot", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1));
        check_u32("budget_ends_at_branch_resumes_in_slot", "pc", CODE + 4, r->cpu.pc);
        check_u32("budget_ends_at_branch_resumes_in_slot", "next_pc", CODE + 12, r->cpu.next_pc);
        check_u32("budget_ends_at_branch_resumes_in_slot", "delay_slot", 1, r->cpu.delay_slot);
        check_result("budget_ends_at_branch_resumes_in_slot", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1));
        check_reg32(&r->cpu, T1, 7, "budget_ends_at_branch_resumes_in_slot");
        check_u32("budget_ends_at_branch_resumes_in_slot", "pc after slot", CODE + 12, r->cpu.pc);
        check_u32("budget_ends_at_branch_resumes_in_slot", "delay_slot after slot", 0, r->cpu.delay_slot);
        check_result("budget_ends_at_branch_resumes_in_slot", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, 0, "budget_ends_at_branch_resumes_in_slot");
        check_reg32(&r->cpu, T3, 9, "budget_ends_at_branch_resumes_in_slot");
        check_u32("budget_ends_at_branch_resumes_in_slot", "steps", 4, r->cpu.steps);
    }
    /* Budget exhausted at a not-taken likely branch: the annulled slot is
       skipped when execution resumes. */
    {
        const uint32_t program[5] = {AI(T0, 1), BEQL(T0, T1, 2), AI(T2, 7), AI(T3, 8), BREAK};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        check_result("budget_ends_at_annulling_branch_skips_slot", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1));
        check_result("budget_ends_at_annulling_branch_skips_slot", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1));
        check_u32("budget_ends_at_annulling_branch_skips_slot", "pc", CODE + 12, r->cpu.pc);
        check_u32("budget_ends_at_annulling_branch_skips_slot", "next_pc", CODE + 16, r->cpu.next_pc);
        check_u32("budget_ends_at_annulling_branch_skips_slot", "delay_slot", 0, r->cpu.delay_slot);
        check_result("budget_ends_at_annulling_branch_skips_slot", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T2, 0, "budget_ends_at_annulling_branch_skips_slot");
        check_reg32(&r->cpu, T3, 8, "budget_ends_at_annulling_branch_skips_slot");
    }
    /* Lifetime instruction limit: checked before each fetch. */
    {
        const uint32_t program[5] = {AI(T0, 1), AI(T1, 2), AI(T2, 3), AI(T3, 4), BREAK};
        unsigned i;
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        r->cpu.instruction_limit = 3;
        check_result("lifetime_limit_stops_before_fourth_instruction", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1000));
        check_u32("lifetime_limit_stops_before_fourth_instruction", "steps", 3, r->cpu.steps);
        check_u32("lifetime_limit_stops_before_fourth_instruction", "pc", CODE + 12, r->cpu.pc);
        check_reg32(&r->cpu, T2, 3, "lifetime_limit_stops_before_fourth_instruction");
        check_reg32(&r->cpu, T3, 0, "lifetime_limit_stops_before_fourth_instruction");
        snapshot(&before, &r->cpu);
        for (i = 0; i < 2; ++i)
            check_result("lifetime_limit_stops_before_fourth_instruction", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1000));
        snapshot(&after, &r->cpu);
        compare_snapshots(&before, &after, "lifetime_limit_stops_before_fourth_instruction");
    }
    {
        const uint32_t program[3] = {AI(T0, 1), AI(T1, 2), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        r->cpu.instruction_limit = 0;
        check_result("lifetime_limit_zero_executes_nothing", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1000));
        check_u32("lifetime_limit_zero_executes_nothing", "steps", 0, r->cpu.steps);
        check_u32("lifetime_limit_zero_executes_nothing", "pc", CODE, r->cpu.pc);
        check_reg32(&r->cpu, T0, 0, "lifetime_limit_zero_executes_nothing");
    }
    {
        const uint32_t program[3] = {AI(T0, 1), AI(T1, 2), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        r->cpu.instruction_limit = 3;
        check_result("lifetime_limit_allows_break_as_last_instruction", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 1000));
        check_u32("lifetime_limit_allows_break_as_last_instruction", "steps", 3, r->cpu.steps);
        rig_load(r, program, 3, 0);
        r->cpu.instruction_limit = 2;
        check_result("lifetime_limit_one_short_stops_at_break", EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 1000));
        check_u32("lifetime_limit_one_short_stops_at_break", "steps", 2, r->cpu.steps);
        check_u32("lifetime_limit_one_short_stops_at_break", "pc", CODE + 8, r->cpu.pc);
        check_u32("lifetime_limit_one_short_stops_at_break", "halted", 0, r->cpu.halted);
    }
    /* Instruction fetch boundaries on an eight-byte code page. */
    {
        const uint32_t program[2] = {AI(T0, 1), AI(T1, 2)};
        ++g_scenarios;
        rig_tiny(r);
        put(r->fixture.code, 0, program[0]);
        put(r->fixture.code, 1, program[1]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
        check_result("fetch_past_code_region_end_faults", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("fetch_past_code_region_end_faults", "fault_pc", CODE + 8, r->cpu.fault_pc);
        check_u32("fetch_past_code_region_end_faults", "pc", CODE + 8, r->cpu.pc);
        check_u32("fetch_past_code_region_end_faults", "instruction", 0, r->cpu.instruction);
        check_u32("fetch_past_code_region_end_faults", "steps", 2, r->cpu.steps);
        check_reg32(&r->cpu, T1, 2, "fetch_past_code_region_end_faults");
    }
    {
        const uint32_t program[2] = {AI(T0, 1), BEQ(T0, 0, 1)};
        ++g_scenarios;
        rig_tiny(r);
        put(r->fixture.code, 0, program[0]);
        put(r->fixture.code, 1, program[1]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, NULL, NULL));
        check_result("branch_in_last_word_faults_fetching_its_slot", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("branch_in_last_word_faults_fetching_its_slot", "fault_pc", CODE + 8, r->cpu.fault_pc);
        check_u32("branch_in_last_word_faults_fetching_its_slot", "next_pc", CODE + 8 + 4, r->cpu.next_pc);
        check_u32("branch_in_last_word_faults_fetching_its_slot", "delay_slot", 1, r->cpu.delay_slot);
        check_u32("branch_in_last_word_faults_fetching_its_slot", "steps", 2, r->cpu.steps);
    }
    /* ee_cpu_init rejects unusable entries and leaves the CPU untouched. */
    {
        EECpu cpu;
        uint8_t raw[sizeof cpu];
        const uint32_t entries[] = {CODE + 1, CODE + 2, CODE + 3, 0x3000, CODE + CODE_BYTES - 2, 0xfffffffcu};
        size_t i;
        ++g_scenarios;
        rig_init(r);
        for (i = 0; i < sizeof entries / sizeof *entries; ++i) {
            char field[48];
            memset(raw, 0x3c, sizeof raw);
            memcpy(&cpu, raw, sizeof cpu);
            snprintf(field, sizeof field, "entry 0x%08x", (unsigned)entries[i]);
            int accepted = ee_cpu_init(&cpu, &r->memory, entries[i], NULL, NULL);
            record("ee_cpu_init_rejects_entry", field, "0", accepted ? "1" : "0", !accepted);
            check_bytes("ee_cpu_init_rejects_entry", "EECpu bytes", raw, &cpu, sizeof cpu);
        }
        check_canaries(r, "ee_cpu_init_rejects_entry");
    }
    /* ee_cpu_init resets every field; ee_cpu_run rejects null state. */
    {
        EECpu cpu;
        uint8_t raw[sizeof cpu];
        ++g_scenarios;
        rig_init(r);
        memset(raw, 0xff, sizeof raw);
        memcpy(&cpu, raw, sizeof cpu);
        record("ee_cpu_init_resets_state", "result", "1", ee_cpu_init(&cpu, &r->memory, CODE, NULL, NULL) ? "1" : "0",
               ee_cpu_init(&cpu, &r->memory, CODE, NULL, NULL));
        check_u32("ee_cpu_init_resets_state", "pc", CODE, cpu.pc);
        check_u32("ee_cpu_init_resets_state", "next_pc", CODE + 4, cpu.next_pc);
        check_u32("ee_cpu_init_resets_state", "steps", 0, cpu.steps);
        check_u32("ee_cpu_init_resets_state", "instruction_limit", EE_CPU_DEFAULT_LIMIT, cpu.instruction_limit);
        check_u32("ee_cpu_init_resets_state", "delay_slot", 0, cpu.delay_slot);
        check_u32("ee_cpu_init_resets_state", "halted", 0, cpu.halted);
        check_u32("ee_cpu_init_resets_state", "faulted", 0, cpu.faulted);
        check_u32("ee_cpu_init_resets_state", "hi", 0, cpu.hi);
        check_u32("ee_cpu_init_resets_state", "gpr[31].lo", 0, cpu.gpr[31].lo);
        check_u32("ee_cpu_init_resets_state", "fcr31", 0, cpu.fcr31);
        record("ee_cpu_init_resets_state", "syscall", "NULL", cpu.syscall ? "set" : "NULL", cpu.syscall == NULL);
        record("ee_cpu_init_resets_state", "syscall_context", "NULL",
               cpu.syscall_context ? "set" : "NULL", cpu.syscall_context == NULL);
        check_result("ee_cpu_run_null_cpu", EE_CPU_FAULT, ee_cpu_run(NULL, 1));
        cpu.memory = NULL;
        check_result("ee_cpu_run_null_memory", EE_CPU_FAULT, ee_cpu_run(&cpu, 1));
    }
}

/* ---------------------------------------------------- syscall interpreter */

static void section_syscall_mechanics(Rig *r) {
    /* Without a callback every syscall is unhandled: PC does not advance,
       the number is recorded, and no register after the syscall changes. */
    {
        const uint32_t program[3] = {I(9, 0, 3, 77), UINT32_C(12), AI(T0, 5)};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("syscall_without_callback_is_unhandled", EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_without_callback_is_unhandled", "syscall_number", 77, r->cpu.syscall_number);
        check_u32("syscall_without_callback_is_unhandled", "pc", CODE + 4, r->cpu.pc);
        check_u32("syscall_without_callback_is_unhandled", "next_pc", CODE + 8, r->cpu.next_pc);
        check_u32("syscall_without_callback_is_unhandled", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("syscall_without_callback_is_unhandled", "faulted", 0, r->cpu.faulted);
        check_u32("syscall_without_callback_is_unhandled", "instruction", 12, r->cpu.instruction);
        check_reg32(&r->cpu, T0, 0, "syscall_without_callback_is_unhandled");
    }
    /* The 20-bit code field selects the number. */
    {
        const uint32_t program[3] = {SYSCALL_WITH_CODE(0xfffff), AI(T0, 6), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        check_result("syscall_uses_20_bit_code_field", EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_uses_20_bit_code_field", "syscall_number", 0xfffff, r->cpu.syscall_number);
    }
    /* A handled syscall advances to the next instruction exactly once. */
    {
        Callback callback = {0, 0, NULL, NULL, 1};
        const uint32_t program[3] = {SYSCALL_WITH_CODE(5), AI(T0, 6), BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, counting_callback, &callback));
        check_result("syscall_handled_callback_continues", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_handled_callback_continues", "calls", 1, callback.calls);
        check_u32("syscall_handled_callback_continues", "number", 5, callback.last_number);
        record("syscall_handled_callback_continues", "cpu pointer", "cpu",
               callback.last_cpu == &r->cpu ? "cpu" : "other", callback.last_cpu == &r->cpu);
        record("syscall_handled_callback_continues", "context", "callback",
               callback.last_context == &callback ? "callback" : "other", callback.last_context == &callback);
        check_u32("syscall_handled_callback_continues", "syscall_number", 5, r->cpu.syscall_number);
        check_reg32(&r->cpu, T0, 6, "syscall_handled_callback_continues");
        check_u32("syscall_handled_callback_continues", "steps", 3, r->cpu.steps);
        check_u32("syscall_handled_callback_continues", "faulted", 0, r->cpu.faulted);
        check_u32("syscall_handled_callback_continues", "pc", CODE + 8, r->cpu.pc);
    }
    /* A negative callback result is a fault at the syscall. */
    {
        Callback callback = {0, 0, NULL, NULL, -7};
        const uint32_t program[3] = {AI(T0, 5), SYSCALL_WITH_CODE(5), AI(T0, 6)};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, counting_callback, &callback));
        check_result("syscall_callback_negative_faults", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_callback_negative_faults", "calls", 1, callback.calls);
        check_u32("syscall_callback_negative_faults", "fault_pc", CODE + 4, r->cpu.fault_pc);
        check_u32("syscall_callback_negative_faults", "pc", CODE + 4, r->cpu.pc);
        check_u32("syscall_callback_negative_faults", "instruction", SYSCALL_WITH_CODE(5), r->cpu.instruction);
        check_u32("syscall_callback_negative_faults", "faulted", 1, r->cpu.faulted);
        check_u32("syscall_callback_negative_faults", "steps", 2, r->cpu.steps);
        check_reg32(&r->cpu, T0, 5, "syscall_callback_negative_faults");
    }
    /* A callback returning zero is the explicit "unhandled" answer. */
    {
        Callback callback = {0, 0, NULL, NULL, 0};
        const uint32_t program[2] = {SYSCALL_WITH_CODE(9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, counting_callback, &callback));
        check_result("syscall_callback_zero_is_unhandled", EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
        check_u32("syscall_callback_zero_is_unhandled", "calls", 1, callback.calls);
        check_u32("syscall_callback_zero_is_unhandled", "pc", CODE, r->cpu.pc);
    }
    /* CHARACTERIZATION (audit finding PD-04): re-running an unhandled
       syscall charges one more instruction to `steps` each time, so polling
       eventually turns SYSCALL_UNHANDLED into BUDGET at the lifetime limit.
       The runtime team must decide whether retries should be free. */
    {
        const uint32_t program[2] = {SYSCALL_WITH_CODE(4), BREAK};
        unsigned i;
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        for (i = 1; i <= 3; ++i) {
            check_result("characterized_pd04_unhandled_syscall_retries_are_counted",
                         EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
            check_u32("characterized_pd04_unhandled_syscall_retries_are_counted", "steps", i, r->cpu.steps);
        }
        r->cpu.instruction_limit = 3;
        check_result("characterized_pd04_unhandled_syscall_retries_are_counted",
                     EE_CPU_BUDGET, ee_cpu_run(&r->cpu, 64));
        check_u32("characterized_pd04_unhandled_syscall_retries_are_counted", "steps", 3, r->cpu.steps);
        check_u32("characterized_pd04_unhandled_syscall_retries_are_counted", "pc", CODE, r->cpu.pc);
    }
}

/* ------------------------------------------------------------------- CP0 */

static void section_cp0(Rig *r) {
    /* CP0 Count is the number of executed instructions including the read. */
    {
        const uint32_t program[4] = {AI(T0, 1), MFC0(T1, 9), MFC0(T2, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("mfc0_count_is_executed_instruction_count", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 2, "mfc0_count_is_executed_instruction_count");
        check_reg32(&r->cpu, T2, 3, "mfc0_count_is_executed_instruction_count");
    }
    {
        const uint32_t program[4] = {I(9, 0, 4, 0x1234), MTC0(4, 12), MFC0(T1, 12), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("mtc0_then_mfc0_round_trip", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("mtc0_then_mfc0_round_trip", "cop0[12]", 0x1234, r->cpu.cop0[12]);
        check_reg32(&r->cpu, T1, 0x1234, "mtc0_then_mfc0_round_trip");
    }
    /* A stored Count is shadowed by the live instruction counter. */
    {
        const uint32_t program[4] = {I(9, 0, 4, 99), MTC0(4, 9), MFC0(T1, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("mtc0_count_is_shadowed_by_step_counter", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 3, "mtc0_count_is_shadowed_by_step_counter");
    }
    /* CHARACTERIZATION (audit finding CD-01): MTC0 copies the GPR indexed
       by rs ($4) rather than the rt register named by the instruction. */
    {
        const uint32_t program[4] = {I(9, 0, 4, 0x1111), AI(T0, 0x2222), MTC0(T0, 13), BREAK};
        ++g_scenarios;
        rig_load(r, program, 4, 0);
        check_result("characterized_cd01_mtc0_source_register", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("characterized_cd01_mtc0_source_register", "cop0[13]",
                  ZAI_PINNED(0x1111, 0x2222), r->cpu.cop0[13]);
    }
    /* EI sets Status.ER (bit 0) and leaves the other bits alone. */
    {
        const uint32_t program[3] = {EI, EI, BREAK};
        ++g_scenarios;
        rig_load(r, program, 3, 0);
        r->cpu.cop0[12] = 0x10;
        check_result("ei_sets_status_bit_zero", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("ei_sets_status_bit_zero", "cop0[12]", 0x11, r->cpu.cop0[12]);
        check_u32("ei_sets_status_bit_zero", "steps", 3, r->cpu.steps);
    }
    {
        const uint32_t unsupported[] = {UINT32_C(0x42000018) /* ERET */, UINT32_C(0x42000020) /* DI */,
                                        UINT32_C(0x42000001) /* CO format, unsupported function */};
        size_t i;
        ++g_scenarios;
        for (i = 0; i < sizeof unsupported / sizeof *unsupported; ++i) {
            char field[32];
            const uint32_t program[2] = {unsupported[i], BREAK};
            EECpuResult result;
            rig_load(r, program, 2, 0);
            result = ee_cpu_run(&r->cpu, 64);
            snprintf(field, sizeof field, "word 0x%08x", (unsigned)unsupported[i]);
            record("unsupported_cop0_faults", field, "EE_CPU_FAULT",
                   result_name(result), result == EE_CPU_FAULT);
        }
    }
    {
        const uint32_t program[2] = {MFC0(0, 12), BREAK};
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        r->cpu.cop0[12] = 0x1234;
        check_result("mfc0_to_register_zero_discards", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, 0, 0, "mfc0_to_register_zero_discards");
        check_u32("mfc0_to_register_zero_discards", "cop0[12]", 0x1234, r->cpu.cop0[12]);
    }
}

/* ------------------------------------------------------------ COP1 branches */

/* idx0: bc1xx +2 (-> idx3)   idx1: addiu $t1,7 (slot)   idx2: addiu $t2,8
   idx3: addiu $t3,9          idx4: break */
static void bc1_case(Rig *r, const char *name, uint32_t instruction, int cc_set,
                     int taken, int likely) {
    const uint32_t program[5] = {instruction, AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};

    ++g_scenarios;
    rig_load(r, program, 5, 0);
    r->cpu.fcr31 = cc_set ? UINT32_C(0x00800000) : 0;
    check_result(name, EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
    check_reg32(&r->cpu, T1, taken ? 7 : likely ? 0 : 7, name);
    check_reg32(&r->cpu, T2, taken ? 0 : 8, name);
    check_reg32(&r->cpu, T3, 9, name);
    check_u32(name, "steps", (taken || likely) ? 4u : 5u, r->cpu.steps);
    check_canaries(r, name);
}

static void section_bc1(Rig *r) {
    bc1_case(r, "bc1f_taken_when_cc_clear", BC1F(2), 0, 1, 0);
    bc1_case(r, "bc1f_not_taken_when_cc_set", BC1F(2), 1, 0, 0);
    bc1_case(r, "bc1t_taken_when_cc_set", BC1T(2), 1, 1, 0);
    bc1_case(r, "bc1t_not_taken_when_cc_clear", BC1T(2), 0, 0, 0);
    bc1_case(r, "bc1fl_taken_executes_slot", BC1FL(2), 0, 1, 1);
    bc1_case(r, "bc1fl_not_taken_annuls_slot", BC1FL(2), 1, 0, 1);
    bc1_case(r, "bc1tl_taken_executes_slot", BC1TL(2), 1, 1, 1);
    bc1_case(r, "bc1tl_not_taken_annuls_slot", BC1TL(2), 0, 0, 1);
    /* Only CC0 (bit 23) decides; every other FCR31 bit is ignored. */
    {
        const uint32_t program[5] = {BC1F(2), AI(T1, 7), AI(T2, 8), AI(T3, 9), BREAK};
        ++g_scenarios;
        rig_load(r, program, 5, 0);
        r->cpu.fcr31 = UINT32_C(0xff7fffff);
        check_result("bc1f_ignores_other_condition_bits", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_reg32(&r->cpu, T1, 7, "bc1f_ignores_other_condition_bits");
        check_reg32(&r->cpu, T2, 0, "bc1f_ignores_other_condition_bits");
        check_reg32(&r->cpu, T3, 9, "bc1f_ignores_other_condition_bits");
        check_u32("bc1f_ignores_other_condition_bits", "fcr31", UINT32_C(0xff7fffff), r->cpu.fcr31);
    }
    {
        const uint32_t program[2] = {BC1F(2) | (UINT32_C(4) << 16), BREAK};
        ++g_scenarios;
        rig_load(r, program, 2, 0);
        check_result("bc1_rt_above_3_faults", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("bc1_rt_above_3_faults", "fault_pc", CODE, r->cpu.fault_pc);
    }
}


/* -------------------------------------------- deterministic budget comparison */

/* A guest program with a loop, memory traffic, HI/LO, a call and 128-bit
   loads/stores.  Word indices are in the comments.
     0: addiu $t0,zero,4       1: addiu $t1,zero,0      2: addiu $t2,zero,DATA
     3: addiu $t0,$t0,-1   (loop)                      4: addu $t1,$t1,$t0
     5: sw $t1,0($t2)          6: lw $t3,0($t2)         7: bne $t0,zero,-5 (-> 3)
     8: addiu $t4,$t4,1 (slot) 9: mult $t1,$t3         10: mfhi $t5      11: mflo $t6
    12: jal -> 15             13: addiu $t7,$t7,1 (slot) 14: end word (BREAK / BAD / syscall)
    15: ld $t8,8($t2)         16: sq $t8,16($t2)       17: lq $t9,16($t2)
    18: jr $ra                19: addiu $t4,$t4,1 (slot) */
#define END_WORD 14
static void build_comparison_program(uint32_t *program, uint32_t end_word) {
    program[0] = AI(T0, 4);
    program[1] = AI(T1, 0);
    program[2] = AI(T2, DATA);
    program[3] = ADDIU(T0, T0, 0xffff);
    program[4] = R(T1, T0, T1, 0, 33);
    program[5] = I(43, T2, T1, 0);
    program[6] = I(35, T2, T3, 0);
    program[7] = BNE(T0, 0, 0xfffb);
    program[8] = ADDIU(T4, T4, 1);
    program[9] = R(T1, T3, 0, 0, 24);
    program[10] = R(0, 0, T5, 0, 16);
    program[11] = R(0, 0, T6, 0, 18);
    program[12] = JAL((CODE + 15 * 4) / 4);
    program[13] = ADDIU(T7, T7, 1);
    program[14] = end_word;
    program[15] = I(55, T2, 24, 8);
    program[16] = I(31, T2, 24, 16);
    program[17] = I(30, T2, 25, 16);
    program[18] = JR(RA);
    program[19] = ADDIU(T4, T4, 1);
}

/* Expected data image: the loop's last sum at DATA+0, the quadword store
   (eight 0x5a bytes from LD followed by eight zero bytes) at DATA+16. */
static void expected_image(uint8_t *image) {
    memset(image, FILL, DATA_BYTES);
    memset(image, 0, 4);          /* SW stores the little-endian word 6 */
    image[0] = 6;
    memset(image + 24, 0, 8);
}

static const uint32_t mixed_budgets[] = {3, 1, 7, 2, 5, 1, 1, 9, 4, 2, 6, 1, 8};

/* Runs the program with one large budget (A), repeated budgets of one (B)
   and the cycling mixed budget sequence (C), then compares architectural
   state and guest memory across all three. */
static void compare_budget_schedules(Rig *r, const char *name, uint32_t end_word,
                                     EECpuResult expected_result) {
    Rig b, c;
    uint32_t program[20];
    Snapshot sa, sb, sc;
    uint8_t image[DATA_BYTES], data_b[DATA_BYTES], data_c[DATA_BYTES];
    unsigned calls_b = 0, calls_c = 0, i = 0;

    ++g_scenarios;
    build_comparison_program(program, end_word);
    expected_image(image);

    rig_init(r);
    rig_load(r, program, 20, 0);
    check_result(name, expected_result, ee_cpu_run(&r->cpu, 10000));
    snapshot(&sa, &r->cpu);
    check_bytes(name, "one-shot data image", image, r->fixture.data, DATA_BYTES);

    rig_init(&b);
    rig_load(&b, program, 20, 0);
    while (ee_cpu_run(&b.cpu, 1) == EE_CPU_BUDGET && calls_b < 10000)
        ++calls_b;
    ++calls_b;
    snapshot(&sb, &b.cpu);
    memcpy(data_b, b.fixture.data, DATA_BYTES);

    rig_init(&c);
    rig_load(&c, program, 20, 0);
    while (ee_cpu_run(&c.cpu, mixed_budgets[i]) == EE_CPU_BUDGET && calls_c < 10000) {
        ++calls_c;
        i = (i + 1) % (sizeof mixed_budgets / sizeof *mixed_budgets);
    }
    ++calls_c;
    snapshot(&sc, &c.cpu);
    memcpy(data_c, c.fixture.data, DATA_BYTES);

    compare_snapshots(&sa, &sb, name);
    compare_snapshots(&sa, &sc, name);
    check_bytes(name, "single-step data image", image, data_b, DATA_BYTES);
    check_bytes(name, "mixed-budget data image", image, data_c, DATA_BYTES);
    /* Each single-instruction call retires one instruction; the call that
       executes the terminal word returns the terminal result. */
    check_u32(name, "single-step call count", sa.steps, calls_b);
    check_u32(name, "steps", 38, sa.steps);
    check_canaries(r, name);
    check_canaries(&b, name);
    check_canaries(&c, name);
}

static void section_budget_equivalence(Rig *r) {
    Rig one;
    uint32_t program[20];
    uint8_t image[DATA_BYTES];

    compare_budget_schedules(r, "budget_schedules_agree_halted", BREAK, EE_CPU_HALTED);
    compare_budget_schedules(r, "budget_schedules_agree_fault", BAD, EE_CPU_FAULT);
    compare_budget_schedules(r, "budget_schedules_agree_unhandled_syscall", SYSCALL_WITH_CODE(291),
                             EE_CPU_SYSCALL_UNHANDLED);

    /* Independently derived final state of the halted run. */
    ++g_scenarios;
    build_comparison_program(program, BREAK);
    expected_image(image);
    rig_init(&one);
    rig_load(&one, program, 20, 0);
    check_result("comparison_program_expected_state", EE_CPU_HALTED, ee_cpu_run(&one.cpu, 10000));
    check_reg32(&one.cpu, T0, 0, "comparison_program_expected_state");
    check_reg32(&one.cpu, T1, 6, "comparison_program_expected_state");
    check_reg32(&one.cpu, T2, DATA, "comparison_program_expected_state");
    check_reg32(&one.cpu, T3, 6, "comparison_program_expected_state");
    check_reg32(&one.cpu, T4, 5, "comparison_program_expected_state");
    check_reg32(&one.cpu, T5, 0, "comparison_program_expected_state");
    check_reg32(&one.cpu, T6, 36, "comparison_program_expected_state");
    check_reg32(&one.cpu, T7, 1, "comparison_program_expected_state");
    check_u64("comparison_program_expected_state", "gpr[24].lo", UINT64_C(0x5a5a5a5a5a5a5a5a), one.cpu.gpr[24].lo);
    check_u64("comparison_program_expected_state", "gpr[25].lo", UINT64_C(0x5a5a5a5a5a5a5a5a), one.cpu.gpr[25].lo);
    check_u64("comparison_program_expected_state", "gpr[25].hi", 0, one.cpu.gpr[25].hi);
    check_reg32(&one.cpu, RA, CODE + 14 * 4, "comparison_program_expected_state");
    check_u64("comparison_program_expected_state", "lo", 36, one.cpu.lo);
    check_u64("comparison_program_expected_state", "hi", 0, one.cpu.hi);
    check_u32("comparison_program_expected_state", "steps", 38, one.cpu.steps);
    check_u32("comparison_program_expected_state", "pc", CODE + 14 * 4, one.cpu.pc);
    check_bytes("comparison_program_expected_state", "data", image, one.fixture.data, DATA_BYTES);
}

int main(void) {
    Rig rig;

    rig_init(&rig);
    section_branches(&rig);
    section_link_branches(&rig);
    section_jumps(&rig);
    section_delay_slots(&rig);
    section_execution_state(&rig);
    section_syscall_mechanics(&rig);
    section_cp0(&rig);
    section_bc1(&rig);
    section_budget_equivalence(&rig);

    printf("%s rdr_zai_ee_control_flow: %u scenarios, %u checks, %u failures%s\n",
           g_failures ? "FAIL" : "PASS", g_scenarios, g_checks, g_failures,
           ZAI_EE_STRICT ? " (ZAI_EE_STRICT=1)" : "");
    return g_failures ? 1 : 0;
}
