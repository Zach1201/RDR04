/*
 * tests/zai_ee_services.c
 *
 * Z.ai EE startup-service contract regression suite (RDR04 Phase 0).
 *
 * Exercises ee_platform_init and ee_platform_syscall (native/ee_cpu.c) for
 * the two implemented services -- SetupThread (syscall 60) and SetupHeap
 * (syscall 61) -- and for the generic unhandled-service answer.  Guest
 * addresses are synthetic; the only non-trivial constants are the documented
 * example request in EE_RUNTIME.md.  No additional kernel service is
 * implemented here and no successful response is fabricated: a test-local
 * callback is used only to observe the documented callback interface.
 *
 * No external libraries, no private images, no assertions that vanish under
 * NDEBUG, no undefined behavior in this test code.
 *
 * Exit status: 0 when every check passes, 1 otherwise.
 */
#include "ee_cpu.h"

#include <stdio.h>
#include <string.h>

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

static void check_u32(const char *name, const char *field, uint32_t expected,
                      uint32_t actual) {
    char e[24], a[24];
    snprintf(e, sizeof e, "0x%08x", (unsigned)expected);
    snprintf(a, sizeof a, "0x%08x", (unsigned)actual);
    record(name, field, e, a, expected == actual);
}

static void check_int(const char *name, const char *field, int expected, int actual) {
    char e[16], a[16];
    snprintf(e, sizeof e, "%d", expected);
    snprintf(a, sizeof a, "%d", actual);
    record(name, field, e, a, expected == actual);
}

static void check_result(const char *name, EECpuResult expected, EECpuResult actual) {
    const char *e = expected == EE_CPU_HALTED ? "EE_CPU_HALTED" :
                    expected == EE_CPU_FAULT ? "EE_CPU_FAULT" :
                    expected == EE_CPU_SYSCALL_UNHANDLED ? "EE_CPU_SYSCALL_UNHANDLED" : "EE_CPU_BUDGET";
    const char *a = actual == EE_CPU_HALTED ? "EE_CPU_HALTED" :
                    actual == EE_CPU_FAULT ? "EE_CPU_FAULT" :
                    actual == EE_CPU_SYSCALL_UNHANDLED ? "EE_CPU_SYSCALL_UNHANDLED" : "EE_CPU_BUDGET";
    record(name, "result", e, a, expected == actual);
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

#define I(op, rs, rt, imm) (((uint32_t)(op) << 26) | ((uint32_t)(rs) << 21) | \
                             ((uint32_t)(rt) << 16) | ((uint32_t)(imm) & 0xffffu))
#define AI(rt, imm) I(9, 0, rt, imm)
#define R(rs, rt, rd, sa, fn) (((uint32_t)(rs) << 21) | ((uint32_t)(rt) << 16) | \
                                ((uint32_t)(rd) << 11) | ((uint32_t)(sa) << 6) | \
                                ((uint32_t)(fn)))
#define BREAK UINT32_C(13)
#define SYSCALL_WITH_CODE(code) (UINT32_C(12) | ((uint32_t)(code) << 6))
#define A0 4
#define A1 5
#define A2 6
#define A3 7
#define T0 8
#define V0 2
#define GP 28
#define RA 31

enum { CODE = 0x1000, CODE_BYTES = 0x100,
       STACK_BASE = 0x2000, STACK_BYTES = 0x2000,        /* [0x2000, 0x4000) */
       SMALL_BASE = 0x5000, SMALL_BYTES = 0x100,          /* [0x5000, 0x5100) */
       SCRATCH_BASE = EE_SCRATCHPAD_BASE, SCRATCH_BYTES = EE_SCRATCHPAD_BYTES,
       UNMAPPED = 0x9000 };
/* The gap [0x4000, 0x5000) between the stack and small regions is unmapped. */

static uint8_t scratchpad[SCRATCH_BYTES];

typedef struct {
    uint8_t before[16];
    uint8_t code[CODE_BYTES];
    uint8_t between[16];
    uint8_t stack[STACK_BYTES];
    uint8_t after[16];
} Fixture;

typedef struct {
    Fixture fixture;
    uint8_t small[SMALL_BYTES];
    EEMemoryRegion regions[4];
    EEMemory memory;
    EECpu cpu;
    EEPlatform platform;
} Rig;

static void put(uint8_t *code, unsigned index, uint32_t word) {
    code[index * 4] = (uint8_t)word;
    code[index * 4 + 1] = (uint8_t)(word >> 8);
    code[index * 4 + 2] = (uint8_t)(word >> 16);
    code[index * 4 + 3] = (uint8_t)(word >> 24);
}

static void rig_init(Rig *r) {
    memset(r, 0, sizeof *r);
    memset(r->fixture.before, 0xa5, 16);
    memset(r->fixture.between, 0xa5, 16);
    memset(r->fixture.after, 0xa5, 16);
    r->regions[0] = (EEMemoryRegion){CODE, CODE_BYTES, r->fixture.code};
    r->regions[1] = (EEMemoryRegion){STACK_BASE, STACK_BYTES, r->fixture.stack};
    r->regions[2] = (EEMemoryRegion){SMALL_BASE, SMALL_BYTES, r->small};
    r->regions[3] = (EEMemoryRegion){SCRATCH_BASE, SCRATCH_BYTES, scratchpad};
    PRECONDITION(ee_memory_init(&r->memory, r->regions, 4));
    PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, ee_platform_syscall, &r->platform));
    PRECONDITION(ee_platform_init(&r->platform, &r->memory));
}

static void check_canaries(Rig *r, const char *name) {
    int ok = 1;
    for (unsigned i = 0; i < 16; ++i)
        ok = ok && r->fixture.before[i] == 0xa5 && r->fixture.between[i] == 0xa5 &&
             r->fixture.after[i] == 0xa5;
    record(name, "region canaries", "intact", ok ? "intact" : "modified", ok);
}

/* The platform state without the host pointer. */
typedef struct {
    uint32_t thread_gp, thread_stack, thread_stack_size, thread_args, thread_root;
    uint32_t thread_ready, heap_start, heap_end, heap_ready;
} PlatformState;

static void platform_state(PlatformState *s, const EEPlatform *p) {
    s->thread_gp = p->thread_gp; s->thread_stack = p->thread_stack;
    s->thread_stack_size = p->thread_stack_size; s->thread_args = p->thread_args;
    s->thread_root = p->thread_root; s->thread_ready = p->thread_ready;
    s->heap_start = p->heap_start; s->heap_end = p->heap_end; s->heap_ready = p->heap_ready;
}

static void check_platform_state(const char *name, const PlatformState *expected,
                                 const EEPlatform *p) {
    PlatformState actual;
    platform_state(&actual, p);
    check_u32(name, "thread_gp", expected->thread_gp, actual.thread_gp);
    check_u32(name, "thread_stack", expected->thread_stack, actual.thread_stack);
    check_u32(name, "thread_stack_size", expected->thread_stack_size, actual.thread_stack_size);
    check_u32(name, "thread_args", expected->thread_args, actual.thread_args);
    check_u32(name, "thread_root", expected->thread_root, actual.thread_root);
    check_u32(name, "thread_ready", expected->thread_ready, actual.thread_ready);
    check_u32(name, "heap_start", expected->heap_start, actual.heap_start);
    check_u32(name, "heap_end", expected->heap_end, actual.heap_end);
    check_u32(name, "heap_ready", expected->heap_ready, actual.heap_ready);
}

static const PlatformState empty_platform = {0, 0, 0, 0, 0, 0, 0, 0, 0};

#define POISON_LO(i) (UINT64_C(0xabcd000000000000) + (i))

/* Poison every GPR so an unexpected register write is detected. */
static void poison_registers(EECpu *cpu) {
    for (unsigned i = 1; i < 32; ++i)
        cpu->gpr[i] = (EEValue128){POISON_LO(i), 0};
}

static void check_reg_unchanged(const EECpu *cpu, unsigned reg, const char *name) {
    check_u32(name, "register", (uint32_t)POISON_LO(reg), (uint32_t)cpu->gpr[reg].lo);
}

/* Every register except the listed ones must equal its pre-call image. */
static void check_registers_against(const EEValue128 *before, const EECpu *cpu,
                                    const char *name, unsigned except_a, unsigned except_b) {
    for (unsigned i = 1; i < 32; ++i) {
        char field[32];
        uint64_t expected_lo = before[i].lo, expected_hi = before[i].hi;
        if (i == except_a || i == except_b)
            continue;
        snprintf(field, sizeof field, "gpr[%u].lo", i);
        record(name, field, "pre-call value", "modified", expected_lo == cpu->gpr[i].lo);
        snprintf(field, sizeof field, "gpr[%u].hi", i);
        record(name, field, "pre-call value", "modified", expected_hi == cpu->gpr[i].hi);
    }
}

/* Every register must still hold its poison (for CPUs given no arguments). */
static void check_registers(const EECpu *cpu, const char *name, unsigned except_a,
                            unsigned except_b) {
    for (unsigned i = 1; i < 32; ++i)
        if (i != except_a && i != except_b)
            check_reg_unchanged(cpu, i, name);
}

static void set_args(EECpu *cpu, uint32_t gp, uint32_t stack, uint32_t size,
                     uint32_t args, uint32_t root) {
    cpu->gpr[A0] = (EEValue128){gp, 0};
    cpu->gpr[A1] = (EEValue128){stack, 0};
    cpu->gpr[A2] = (EEValue128){size, 0};
    cpu->gpr[A3] = (EEValue128){args, 0};
    cpu->gpr[T0] = (EEValue128){root, 0};
}

/* ------------------------------------------------------------------ init */

static void section_init(void) {
    Rig a, b;
    EEPlatform platform;
    PlatformState state;
    EECpu *cpu;

    ++g_scenarios;
    check_int("platform_init_rejects_null_platform", "result", 0, ee_platform_init(NULL, NULL));

    ++g_scenarios;
    rig_init(&a);
    check_int("platform_init_rejects_null_memory", "result", 0, ee_platform_init(&platform, NULL));

    ++g_scenarios;
    check_int("platform_init_accepts_valid_memory", "result", 1, ee_platform_init(&platform, &a.memory));
    record("platform_init_accepts_valid_memory", "memory", "caller memory",
           platform.memory == &a.memory ? "caller memory" : "other", platform.memory == &a.memory);
    check_platform_state("platform_init_accepts_valid_memory", &empty_platform, &platform);

    ++g_scenarios; /* reinitialization clears recorded services */
    platform.thread_gp = 1; platform.thread_stack = 2; platform.thread_stack_size = 3;
    platform.thread_args = 4; platform.thread_root = 5; platform.thread_ready = 1;
    platform.heap_start = 6; platform.heap_end = 7; platform.heap_ready = 1;
    check_int("platform_reinit_clears_state", "result", 1, ee_platform_init(&platform, &a.memory));
    check_platform_state("platform_reinit_clears_state", &empty_platform, &platform);

    ++g_scenarios; /* independent instances */
    rig_init(&a);
    rig_init(&b);
    cpu = &a.cpu;
    poison_registers(cpu);
    set_args(cpu, SMALL_BASE, STACK_BASE, 0x100, 0, 0);
    check_int("platform_instances_are_independent", "setup a", 1, ee_platform_syscall(&a.platform, cpu, 60));
    state = empty_platform;
    state.thread_gp = SMALL_BASE; state.thread_stack = STACK_BASE; state.thread_stack_size = 0x100;
    state.thread_ready = 1;
    check_platform_state("platform_instances_are_independent", &state, &a.platform);
    check_platform_state("platform_instances_are_independent", &empty_platform, &b.platform);
    record("platform_instances_are_independent", "b.memory", "b memory",
           b.platform.memory == &b.memory ? "b memory" : "other", b.platform.memory == &b.memory);
    check_canaries(&a, "platform_instances_are_independent");
}

/* ------------------------------------------------------- callback guards */

static void section_guards(void) {
    Rig a, b;
    PlatformState before, after;
    EEPlatform null_platform;

    ++g_scenarios;
    rig_init(&a);
    poison_registers(&a.cpu);
    set_args(&a.cpu, 0, STACK_BASE, 0x100, 0, 0);
    check_int("syscall_null_context_is_rejected", "result", -1, ee_platform_syscall(NULL, &a.cpu, 60));
    check_int("syscall_null_context_is_rejected", "heap", -1, ee_platform_syscall(NULL, &a.cpu, 61));

    ++g_scenarios;
    check_int("syscall_null_cpu_is_rejected", "result", -1, ee_platform_syscall(&a.platform, NULL, 60));
    check_int("syscall_null_cpu_is_rejected", "heap", -1, ee_platform_syscall(&a.platform, NULL, 61));

    ++g_scenarios;
    memset(&null_platform, 0, sizeof null_platform);
    check_int("syscall_platform_without_memory_is_rejected", "result", -1,
              ee_platform_syscall(&null_platform, &a.cpu, 60));

    ++g_scenarios; /* the CPU must be bound to the platform's memory */
    rig_init(&b);
    poison_registers(&b.cpu);
    platform_state(&before, &a.platform);
    check_int("syscall_cpu_memory_mismatch_is_rejected", "thread", -1,
              ee_platform_syscall(&a.platform, &b.cpu, 60));
    check_int("syscall_cpu_memory_mismatch_is_rejected", "heap", -1,
              ee_platform_syscall(&a.platform, &b.cpu, 61));
    check_int("syscall_cpu_memory_mismatch_is_rejected", "other", -1,
              ee_platform_syscall(&a.platform, &b.cpu, 64));
    platform_state(&after, &a.platform);
    check_platform_state("syscall_cpu_memory_mismatch_is_rejected", &before, &a.platform);
    check_registers(&b.cpu, "syscall_cpu_memory_mismatch_is_rejected", 0, 0);
}

/* --------------------------------------------------------- SetupThread */

/* One SetupThread request with explicit expected outcome. */
static void thread_case(Rig *r, const char *name, uint32_t gp, uint32_t stack, uint32_t size,
                        uint32_t args, uint32_t root, int accepted, uint32_t expected_end) {
    PlatformState before, expected;
    EEValue128 before_gpr[32];

    ++g_scenarios;
    rig_init(r);
    poison_registers(&r->cpu);
    set_args(&r->cpu, gp, stack, size, args, root);
    r->cpu.gpr[GP] = (EEValue128){UINT32_C(0x7777), 0};
    memcpy(before_gpr, r->cpu.gpr, sizeof before_gpr);
    platform_state(&before, &r->platform);
    check_int(name, "result", accepted ? 1 : -1, ee_platform_syscall(&r->platform, &r->cpu, 60));
    if (accepted) {
        expected = before;
        expected.thread_gp = gp;
        expected.thread_stack = stack;
        expected.thread_stack_size = size;
        expected.thread_args = args;
        expected.thread_root = root;
        expected.thread_ready = 1;
        check_platform_state(name, &expected, &r->platform);
        check_u32(name, "v0", expected_end, (uint32_t)r->cpu.gpr[V0].lo);
        check_u32(name, "gp register", gp ? gp : 0x7777, (uint32_t)r->cpu.gpr[GP].lo);
        check_registers_against(before_gpr, &r->cpu, name, V0, GP);
    } else {
        check_platform_state(name, &before, &r->platform);
        check_registers_against(before_gpr, &r->cpu, name, 0, 0);
    }
    check_canaries(r, name);
}

static void section_setup_thread(Rig *r) {
    /* Valid requests. */
    thread_case(r, "thread_basic_request", SMALL_BASE, STACK_BASE, 0x1000, SMALL_BASE, CODE,
                1, STACK_BASE + 0x1000);
    thread_case(r, "thread_stack_end_rounds_down_to_16", 0, STACK_BASE, 0x1018, 0, 0,
                1, STACK_BASE + 0x1010);
    thread_case(r, "thread_stack_end_already_aligned", 0, STACK_BASE, 0x1010, 0, 0,
                1, STACK_BASE + 0x1010);
    thread_case(r, "thread_stack_end_rounds_down_from_0x1f", 0, STACK_BASE, 0x101f, 0, 0,
                1, STACK_BASE + 0x1010);
    thread_case(r, "thread_stack_end_at_region_end", 0, STACK_BASE, STACK_BYTES, 0, 0,
                1, STACK_BASE + STACK_BYTES);
    thread_case(r, "thread_stack_in_scratchpad", 0, SCRATCH_BASE, SCRATCH_BYTES, 0, 0,
                1, SCRATCH_BASE + SCRATCH_BYTES);
    thread_case(r, "thread_root_needs_four_mapped_bytes", 0, STACK_BASE, 0x100, 0, CODE + 4,
                1, STACK_BASE + 0x100);
    thread_case(r, "thread_zero_gp_args_root_accepted", 0, STACK_BASE, 0x100, 0, 0,
                1, STACK_BASE + 0x100);
    thread_case(r, "thread_stack_near_region_end", 0, STACK_BASE + STACK_BYTES - 0x40, 0x40, 0, 0,
                1, STACK_BASE + STACK_BYTES);

    /* Invalid stack ranges fail closed. */
    thread_case(r, "thread_stack_size_zero_rejected", 0, STACK_BASE, 0, 0, 0, 0, 0);
    thread_case(r, "thread_stack_too_small_to_align_rejected", 0, STACK_BASE, 8, 0, 0, 0, 0);
    thread_case(r, "thread_stack_size_below_16_at_aligned_base_rejected", 0, STACK_BASE, 15, 0, 0, 0, 0);
    thread_case(r, "thread_stack_unmapped_rejected", 0, UNMAPPED, 0x100, 0, 0, 0, 0);
    thread_case(r, "thread_stack_range_crosses_region_end_rejected", 0, STACK_BASE + STACK_BYTES - 0x80, 0x100, 0, 0, 0, 0);
    thread_case(r, "thread_stack_range_crosses_gap_between_regions_rejected", 0, SMALL_BASE - 0x80, 0x100, 0, 0, 0, 0);
    thread_case(r, "thread_stack_address_wraps_rejected", 0, UINT32_C(0xfffffff8), 0x10, 0, 0, 0, 0);
    thread_case(r, "thread_stack_end_overflows_rejected", 0, UINT32_C(0xffffff00), 0x200, 0, 0, 0, 0);
    thread_case(r, "thread_stack_pointer_at_region_end_rejected", 0, STACK_BASE + STACK_BYTES, 0x10, 0, 0, 0, 0);

    /* Invalid auxiliary pointers fail closed. */
    thread_case(r, "thread_gp_unmapped_rejected", UNMAPPED, STACK_BASE, 0x100, 0, 0, 0, 0);
    thread_case(r, "thread_args_unmapped_rejected", 0, STACK_BASE, 0x100, UNMAPPED, 0, 0, 0);
    thread_case(r, "thread_root_unmapped_rejected", 0, STACK_BASE, 0x100, 0, UNMAPPED, 0, 0);
    thread_case(r, "thread_root_short_of_four_bytes_rejected", 0, STACK_BASE, 0x100, 0, SMALL_BASE + SMALL_BYTES - 3, 0, 0);
    thread_case(r, "thread_gp_at_region_end_rejected", SMALL_BASE + SMALL_BYTES, STACK_BASE, 0x100, 0, 0, 0, 0);

    /* A second request replaces the recorded thread. */
    ++g_scenarios;
    {
        PlatformState expected = empty_platform;
        rig_init(r);
        poison_registers(&r->cpu);
        set_args(&r->cpu, SMALL_BASE, STACK_BASE, 0x100, 0, 0);
        check_int("thread_second_request_replaces_first", "first", 1, ee_platform_syscall(&r->platform, &r->cpu, 60));
        set_args(&r->cpu, 0, SCRATCH_BASE, 0x40, SMALL_BASE, CODE);
        check_int("thread_second_request_replaces_first", "second", 1, ee_platform_syscall(&r->platform, &r->cpu, 60));
        expected.thread_stack = SCRATCH_BASE;
        expected.thread_stack_size = 0x40;
        expected.thread_args = SMALL_BASE;
        expected.thread_root = CODE;
        expected.thread_ready = 1;
        check_platform_state("thread_second_request_replaces_first", &expected, &r->platform);
        check_u32("thread_second_request_replaces_first", "v0", SCRATCH_BASE + 0x40, (uint32_t)r->cpu.gpr[V0].lo);
    }
}


/* ----------------------------------------------------------- SetupHeap */

static void heap_case(Rig *r, const char *name, uint32_t start, uint32_t size,
                      int accepted, uint32_t expected_end) {
    PlatformState before, expected;
    EEValue128 before_gpr[32];

    ++g_scenarios;
    rig_init(r);
    poison_registers(&r->cpu);
    set_args(&r->cpu, start, size, 0, 0, 0);
    memcpy(before_gpr, r->cpu.gpr, sizeof before_gpr);
    platform_state(&before, &r->platform);
    check_int(name, "result", accepted ? 1 : -1, ee_platform_syscall(&r->platform, &r->cpu, 61));
    if (accepted) {
        expected = before;
        expected.heap_start = start;
        expected.heap_end = expected_end;
        expected.heap_ready = 1;
    } else {
        expected = before;
    }
    check_platform_state(name, &expected, &r->platform);
    /* SetupHeap is declared void in the SDK: no register, including $v0, changes. */
    check_registers_against(before_gpr, &r->cpu, name, 0, 0);
    check_canaries(r, name);
}

static void section_setup_heap(Rig *r) {
    heap_case(r, "heap_basic_request", SMALL_BASE, 0x100, 1, SMALL_BASE + 0x100);
    heap_case(r, "heap_partial_region", SMALL_BASE + 0x40, 0x80, 1, SMALL_BASE + 0xc0);
    heap_case(r, "heap_exactly_region_sized", SMALL_BASE, SMALL_BYTES, 1, SMALL_BASE + SMALL_BYTES);
    heap_case(r, "heap_single_byte", SMALL_BASE, 1, 1, SMALL_BASE + 1);
    heap_case(r, "heap_in_stack_region", STACK_BASE + 0x800, 0x400, 1, STACK_BASE + 0xc00);
    heap_case(r, "heap_in_scratchpad", SCRATCH_BASE + 0x100, 0x200, 1, SCRATCH_BASE + 0x300);

    /* Size 0xffffffff is the "to the end of the containing region" sentinel. */
    heap_case(r, "heap_sentinel_uses_containing_region_end", STACK_BASE + 0x800, 0xffffffffu, 1, STACK_BASE + STACK_BYTES);
    heap_case(r, "heap_sentinel_in_small_region", SMALL_BASE, 0xffffffffu, 1, SMALL_BASE + SMALL_BYTES);
    heap_case(r, "heap_sentinel_from_last_byte", STACK_BASE + STACK_BYTES - 1, 0xffffffffu, 1, STACK_BASE + STACK_BYTES);
    heap_case(r, "heap_sentinel_in_scratchpad", SCRATCH_BASE, 0xffffffffu, 1, SCRATCH_BASE + SCRATCH_BYTES);

    /* Invalid requests fail closed and leave heap state alone. */
    heap_case(r, "heap_size_zero_rejected", SMALL_BASE, 0, 0, 0);
    heap_case(r, "heap_start_unmapped_rejected", UNMAPPED, 0x10, 0, 0);
    heap_case(r, "heap_sentinel_start_unmapped_rejected", UNMAPPED, 0xffffffffu, 0, 0);
    heap_case(r, "heap_range_crosses_region_end_rejected", SMALL_BASE + SMALL_BYTES - 0x80, 0x100, 0, 0);
    heap_case(r, "heap_range_crosses_gap_rejected", STACK_BASE + STACK_BYTES - 0x80, 0x100, 0, 0);
    heap_case(r, "heap_range_crosses_gap_from_below_rejected", SMALL_BASE - 0x80, 0x100, 0, 0);
    heap_case(r, "heap_range_overflows_address_space_rejected", UINT32_C(0xfffffff0), 0x20, 0, 0);
    heap_case(r, "heap_start_at_region_end_rejected", SMALL_BASE + SMALL_BYTES, 1, 0, 0);

    /* Heap and thread records are independent; a later request replaces the record. */
    ++g_scenarios;
    {
        PlatformState expected = empty_platform;
        rig_init(r);
        poison_registers(&r->cpu);
        set_args(&r->cpu, SMALL_BASE, STACK_BASE, 0x100, 0, 0);
        check_int("heap_and_thread_records_are_independent", "thread", 1, ee_platform_syscall(&r->platform, &r->cpu, 60));
        set_args(&r->cpu, SMALL_BASE, 0x40, 0, 0, 0);
        check_int("heap_and_thread_records_are_independent", "heap", 1, ee_platform_syscall(&r->platform, &r->cpu, 61));
        set_args(&r->cpu, SMALL_BASE + 0x80, 0x40, 0, 0, 0);
        check_int("heap_and_thread_records_are_independent", "heap again", 1, ee_platform_syscall(&r->platform, &r->cpu, 61));
        expected.thread_gp = SMALL_BASE;
        expected.thread_stack = STACK_BASE;
        expected.thread_stack_size = 0x100;
        expected.thread_ready = 1;
        expected.heap_start = SMALL_BASE + 0x80;
        expected.heap_end = SMALL_BASE + 0xc0;
        expected.heap_ready = 1;
        check_platform_state("heap_and_thread_records_are_independent", &expected, &r->platform);
        /* A rejected thread request leaves both records untouched. */
        set_args(&r->cpu, 0, UNMAPPED, 0x100, 0, 0);
        check_int("heap_and_thread_records_are_independent", "rejected thread", -1, ee_platform_syscall(&r->platform, &r->cpu, 60));
        check_platform_state("heap_and_thread_records_are_independent", &expected, &r->platform);
    }
}

/* ------------------------------------------------- unhandled services */

static void section_unhandled(Rig *r) {
    static const uint32_t numbers[] = {0, 1, 59, 62, 63, 64, 65, 100, 0xfffff};
    PlatformState before;
    EEValue128 before_gpr[32];
    size_t i;

    ++g_scenarios;
    rig_init(r);
    poison_registers(&r->cpu);
    set_args(&r->cpu, SMALL_BASE, STACK_BASE, 0x100, 0, 0);
    check_int("unhandled_services_preserve_state", "thread", 1, ee_platform_syscall(&r->platform, &r->cpu, 60));
    platform_state(&before, &r->platform);
    memcpy(before_gpr, r->cpu.gpr, sizeof before_gpr);
    for (i = 0; i < sizeof numbers / sizeof *numbers; ++i) {
        char field[32];
        snprintf(field, sizeof field, "syscall %u", (unsigned)numbers[i]);
        /* 0 means "not handled here"; the interpreter turns it into
           EE_CPU_SYSCALL_UNHANDLED.  No success value is synthesized. */
        check_int("unhandled_services_preserve_state", field, 0,
                  ee_platform_syscall(&r->platform, &r->cpu, numbers[i]));
    }
    check_platform_state("unhandled_services_preserve_state", &before, &r->platform);
    check_registers_against(before_gpr, &r->cpu, "unhandled_services_preserve_state", 0, 0);
    check_canaries(r, "unhandled_services_preserve_state");
}

/* ------------------------------------- services reached through SYSCALL */

typedef struct {
    EEPlatform *platform;
    unsigned calls;
    uint32_t last_number;
    int reply;
} Trace;

/* Test-local callback: forwards to the platform service and records the call,
   or forces a reply to exercise the callback interface. */
static int trace_callback(void *context, EECpu *cpu, uint32_t number) {
    Trace *trace = context;
    ++trace->calls;
    trace->last_number = number;
    if (trace->reply == 2)
        return ee_platform_syscall(trace->platform, cpu, number);
    return trace->reply;
}

static void section_through_interpreter(Rig *r) {
    Trace trace;
    const uint32_t setup_thread_word = SYSCALL_WITH_CODE(60);
    const uint32_t setup_heap_word = SYSCALL_WITH_CODE(61);

    /* A guest performs SetupThread, moves $v0 to $sp and continues. */
    ++g_scenarios;
    {
        PlatformState expected = empty_platform;
        const uint32_t program[6] = {AI(A0, SMALL_BASE), AI(A1, STACK_BASE), AI(A2, 0x100),
                                     setup_thread_word, R(0, V0, 29, 0, 33), BREAK};
        unsigned i;
        rig_init(r);
        for (i = 0; i < 6; ++i)
            put(r->fixture.code, i, program[i]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, ee_platform_syscall, &r->platform));
        check_result("guest_setup_thread_then_move_sp", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        expected.thread_gp = SMALL_BASE;
        expected.thread_stack = STACK_BASE;
        expected.thread_stack_size = 0x100;
        expected.thread_ready = 1;
        check_platform_state("guest_setup_thread_then_move_sp", &expected, &r->platform);
        check_u32("guest_setup_thread_then_move_sp", "sp", STACK_BASE + 0x100, (uint32_t)r->cpu.gpr[29].lo);
        check_u32("guest_setup_thread_then_move_sp", "steps", 6, r->cpu.steps);
        check_u32("guest_setup_thread_then_move_sp", "syscall_number", 60, r->cpu.syscall_number);
        check_u32("guest_setup_thread_then_move_sp", "faulted", 0, r->cpu.faulted);
        /* The interpreter stamps fault_pc with the syscall's address before
           calling the service, so fault_pc is non-zero after a *handled*
           syscall even though faulted is 0 (audit finding DM-03). */
        check_u32("guest_setup_thread_then_move_sp", "fault_pc after handled syscall", CODE + 12, r->cpu.fault_pc);
    }
    /* The syscall instruction is one instruction; the service does not add steps. */
    ++g_scenarios;
    {
        const uint32_t program[2] = {setup_heap_word, BREAK};
        rig_init(r);
        put(r->fixture.code, 0, program[0]);
        put(r->fixture.code, 1, program[1]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, ee_platform_syscall, &r->platform));
        set_args(&r->cpu, SMALL_BASE, 0x40, 0, 0, 0);
        check_result("guest_setup_heap_counts_one_instruction", EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
        check_u32("guest_setup_heap_counts_one_instruction", "steps", 2, r->cpu.steps);
        check_u32("guest_setup_heap_counts_one_instruction", "heap_end", SMALL_BASE + 0x40, r->platform.heap_end);
    }
    /* A rejected request stops the guest at the syscall with a fault; the
       following instruction never runs and the platform is unchanged. */
    ++g_scenarios;
    {
        const uint32_t program[3] = {setup_thread_word, AI(T0, 5), BREAK};
        EEValue128 before_gpr[32];
        rig_init(r);
        put(r->fixture.code, 0, program[0]);
        put(r->fixture.code, 1, program[1]);
        put(r->fixture.code, 2, program[2]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, ee_platform_syscall, &r->platform));
        poison_registers(&r->cpu);
        set_args(&r->cpu, 0, STACK_BASE, 0, 0, 0);
        memcpy(before_gpr, r->cpu.gpr, sizeof before_gpr);
        check_result("guest_rejected_service_faults_at_syscall", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("guest_rejected_service_faults_at_syscall", "fault_pc", CODE, r->cpu.fault_pc);
        check_u32("guest_rejected_service_faults_at_syscall", "pc", CODE, r->cpu.pc);
        check_u32("guest_rejected_service_faults_at_syscall", "instruction", setup_thread_word, r->cpu.instruction);
        check_u32("guest_rejected_service_faults_at_syscall", "steps", 1, r->cpu.steps);
        check_u32("guest_rejected_service_faults_at_syscall", "syscall_number", 60, r->cpu.syscall_number);
        check_registers_against(before_gpr, &r->cpu, "guest_rejected_service_faults_at_syscall", 0, 0);
        check_platform_state("guest_rejected_service_faults_at_syscall", &empty_platform, &r->platform);
        check_result("guest_rejected_service_faults_at_syscall", EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
        check_u32("guest_rejected_service_faults_at_syscall", "steps after recall", 1, r->cpu.steps);
    }
    /* An unhandled service leaves PC on the syscall so a host can observe or
       resume it; nothing after the syscall executes. */
    ++g_scenarios;
    {
        const uint32_t program[3] = {SYSCALL_WITH_CODE(64), AI(T0, 5), BREAK};
        unsigned i;
        rig_init(r);
        for (i = 0; i < 3; ++i)
            put(r->fixture.code, i, program[i]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, ee_platform_syscall, &r->platform));
        poison_registers(&r->cpu);
        for (i = 0; i < 3; ++i) {
            check_result("guest_unhandled_syscall_preserves_pc", EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
            check_u32("guest_unhandled_syscall_preserves_pc", "pc", CODE, r->cpu.pc);
            check_u32("guest_unhandled_syscall_preserves_pc", "next_pc", CODE + 4, r->cpu.next_pc);
            check_u32("guest_unhandled_syscall_preserves_pc", "syscall_number", 64, r->cpu.syscall_number);
            check_u32("guest_unhandled_syscall_preserves_pc", "faulted", 0, r->cpu.faulted);
        }
        check_reg_unchanged(&r->cpu, T0, "guest_unhandled_syscall_preserves_pc");
        check_platform_state("guest_unhandled_syscall_preserves_pc", &empty_platform, &r->platform);
        /* CHARACTERIZATION (audit finding PD-04): every retry of the same
           unhandled syscall is charged as another executed instruction. */
        check_u32("guest_unhandled_syscall_preserves_pc", "steps after three polls", 3, r->cpu.steps);
        check_canaries(r, "guest_unhandled_syscall_preserves_pc");
    }
    /* The three callback answers observed from the interpreter: 1 continues,
       0 is unhandled, negative faults. */
    ++g_scenarios;
    {
        const uint32_t program[2] = {SYSCALL_WITH_CODE(7), BREAK};
        static const int replies[] = {1, 0, -1, -999};
        size_t i;
        rig_init(r);
        put(r->fixture.code, 0, program[0]);
        put(r->fixture.code, 1, program[1]);
        for (i = 0; i < sizeof replies / sizeof *replies; ++i) {
            char name[48];
            snprintf(name, sizeof name, "callback_reply_%d", replies[i]);
            memset(&trace, 0, sizeof trace);
            trace.reply = replies[i];
            PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, trace_callback, &trace));
            if (replies[i] == 1) {
                check_result(name, EE_CPU_HALTED, ee_cpu_run(&r->cpu, 64));
                check_u32(name, "pc", CODE + 4, r->cpu.pc);
                check_u32(name, "steps", 2, r->cpu.steps);
            } else if (replies[i] == 0) {
                check_result(name, EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
                check_u32(name, "pc", CODE, r->cpu.pc);
            } else {
                check_result(name, EE_CPU_FAULT, ee_cpu_run(&r->cpu, 64));
                check_u32(name, "fault_pc", CODE, r->cpu.fault_pc);
                check_u32(name, "faulted", 1, r->cpu.faulted);
            }
            check_u32(name, "calls", 1, trace.calls);
            check_u32(name, "number", 7, trace.last_number);
        }
    }
    /* A forwarding callback sees exactly the platform's behaviour: SetupThread
       succeeds, $a1 is reloaded with a heap size, SetupHeap succeeds, then
       syscall 64 is reported unhandled and the guest stops there. */
    ++g_scenarios;
    {
        PlatformState expected = empty_platform;
        const uint32_t program[5] = {setup_thread_word, AI(A1, 0x40), setup_heap_word, SYSCALL_WITH_CODE(64), BREAK};
        unsigned i;
        rig_init(r);
        for (i = 0; i < 5; ++i)
            put(r->fixture.code, i, program[i]);
        PRECONDITION(ee_cpu_init(&r->cpu, &r->memory, CODE, trace_callback, &trace));
        memset(&trace, 0, sizeof trace);
        trace.platform = &r->platform;
        trace.reply = 2;
        set_args(&r->cpu, SMALL_BASE, STACK_BASE, 0x100, SMALL_BASE, CODE);
        check_result("forwarding_callback_matches_platform", EE_CPU_SYSCALL_UNHANDLED, ee_cpu_run(&r->cpu, 64));
        check_u32("forwarding_callback_matches_platform", "calls", 3, trace.calls);
        check_u32("forwarding_callback_matches_platform", "last number", 64, trace.last_number);
        check_u32("forwarding_callback_matches_platform", "pc", CODE + 12, r->cpu.pc);
        check_u32("forwarding_callback_matches_platform", "steps", 4, r->cpu.steps);
        expected.thread_gp = SMALL_BASE;
        expected.thread_stack = STACK_BASE;
        expected.thread_stack_size = 0x100;
        expected.thread_args = SMALL_BASE;
        expected.thread_root = CODE;
        expected.thread_ready = 1;
        expected.heap_start = SMALL_BASE;
        expected.heap_end = SMALL_BASE + 0x40;
        expected.heap_ready = 1;
        check_platform_state("forwarding_callback_matches_platform", &expected, &r->platform);
    }
}

/* ------------------------------------ documented example on the EE map */

static uint8_t ee_ram[EE_RAM_BYTES];

static void section_documented_example(void) {
    EEMemoryRegion regions[2];
    EEMemory memory;
    EEPlatform platform;
    EECpu cpu;
    PlatformState expected = empty_platform;

    /* Values from EE_RUNTIME.md: the recovered request uses a stack span of
       [0x01f60000, 0x01f80000) and the aligned stack top is 0x01f80000. */
    ++g_scenarios;
    check_int("documented_request_map", "map", 1,
              ee_memory_map_ee(&memory, regions, ee_ram, sizeof ee_ram, scratchpad, sizeof scratchpad));
    check_int("documented_request_map", "platform", 1, ee_platform_init(&platform, &memory));
    check_int("documented_request_map", "cpu", 1, ee_cpu_init(&cpu, &memory, 0x1000, ee_platform_syscall, &platform));
    set_args(&cpu, 0x00551ff0, 0x01f60000, 0x00020000, 0x0054a000, 0x001001f8);
    check_int("documented_request_setup_thread", "result", 1, ee_platform_syscall(&platform, &cpu, 60));
    check_u32("documented_request_setup_thread", "v0", 0x01f80000, (uint32_t)cpu.gpr[V0].lo);
    check_u32("documented_request_setup_thread", "gp", 0x00551ff0, (uint32_t)cpu.gpr[GP].lo);
    expected.thread_gp = 0x00551ff0;
    expected.thread_stack = 0x01f60000;
    expected.thread_stack_size = 0x00020000;
    expected.thread_args = 0x0054a000;
    expected.thread_root = 0x001001f8;
    expected.thread_ready = 1;
    check_platform_state("documented_request_setup_thread", &expected, &platform);
    set_args(&cpu, 0x0054a000, 0xffffffffu, 0, 0, 0);
    check_int("documented_request_setup_heap", "result", 1, ee_platform_syscall(&platform, &cpu, 61));
    check_u32("documented_request_setup_heap", "heap_end", EE_RAM_BYTES, platform.heap_end);
    check_u32("documented_request_setup_heap", "heap_start", 0x0054a000, platform.heap_start);
    /* Beyond the 32 MiB map nothing is accepted. */
    set_args(&cpu, 0, EE_RAM_BYTES, 0x10, 0, 0);
    check_int("documented_request_beyond_ram", "thread", -1, ee_platform_syscall(&platform, &cpu, 60));
    set_args(&cpu, EE_RAM_BYTES - 4, 8, 0, 0, 0);
    check_int("documented_request_beyond_ram", "heap", -1, ee_platform_syscall(&platform, &cpu, 61));
    set_args(&cpu, 0, EE_RAM_BYTES - 16, 16, 0, 0);
    check_int("documented_request_last_16_bytes_of_ram", "thread", 1, ee_platform_syscall(&platform, &cpu, 60));
    check_u32("documented_request_last_16_bytes_of_ram", "v0", EE_RAM_BYTES, (uint32_t)cpu.gpr[V0].lo);
    set_args(&cpu, EE_RAM_BYTES - 1, 0xffffffffu, 0, 0, 0);
    check_int("documented_request_heap_sentinel_from_last_byte", "heap", 1, ee_platform_syscall(&platform, &cpu, 61));
    check_u32("documented_request_heap_sentinel_from_last_byte", "heap_end", EE_RAM_BYTES, platform.heap_end);
}

int main(void) {
    Rig rig;

    section_init();
    section_guards();
    rig_init(&rig);
    section_setup_thread(&rig);
    section_setup_heap(&rig);
    section_unhandled(&rig);
    section_through_interpreter(&rig);
    section_documented_example();

    printf("%s rdr_zai_ee_services: %u scenarios, %u checks, %u failures\n",
           g_failures ? "FAIL" : "PASS", g_scenarios, g_checks, g_failures);
    return g_failures ? 1 : 0;
}
