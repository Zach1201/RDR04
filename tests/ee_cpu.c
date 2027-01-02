#include "ee_cpu.h"

#include <stdio.h>
#include <string.h>

#define REQUIRE(condition) do { \
    if (!(condition)) { fprintf(stderr, "EE CPU check failed: %d\n", __LINE__); \
                        return 1; } \
} while (0)
#define I(op, rs, rt, imm) (((uint32_t)(op) << 26) | ((uint32_t)(rs) << 21) | \
                             ((uint32_t)(rt) << 16) | ((uint16_t)(imm)))
#define R(rs, rt, rd, sa, fn) (((uint32_t)(rs) << 21) | ((uint32_t)(rt) << 16) | \
                                ((uint32_t)(rd) << 11) | ((uint32_t)(sa) << 6) | (fn))

static void put(uint8_t *code, unsigned index, uint32_t word) {
    code[index * 4] = (uint8_t)word;
    code[index * 4 + 1] = (uint8_t)(word >> 8);
    code[index * 4 + 2] = (uint8_t)(word >> 16);
    code[index * 4 + 3] = (uint8_t)(word >> 24);
}

int main(void) {
    uint8_t code[0x1000] = {0};
    uint8_t data[0x1000] = {0};
    uint8_t stack[0x1000] = {0};
    EEMemoryRegion regions[] = {
        {0x1000, sizeof code, code},
        {0x2000, sizeof data, data},
        {0x3000, sizeof stack, stack}
    };
    EEMemory memory;
    EEPlatform platform;
    EECpu cpu;
    REQUIRE(ee_memory_init(&memory, regions, 3));
    REQUIRE(ee_platform_init(&platform, &memory));

    /* Integer arithmetic and a taken branch execute its delay slot, then
       syscall 60 establishes the logical initial EE thread. */
    put(code, 0, I(9, 0, 8, 7));                 /* addiu t0,zero,7 */
    put(code, 1, I(9, 0, 9, 5));                 /* addiu t1,zero,5 */
    put(code, 2, R(8, 9, 10, 0, 33));            /* addu t2,t0,t1 */
    put(code, 3, I(9, 0, 11, 0x2000));           /* addiu t3,zero,0x2000 */
    put(code, 4, I(43, 11, 10, 0));              /* sw t2,0(t3) */
    put(code, 5, I(4, 10, 10, 2));               /* beq t2,t2,+2 */
    put(code, 6, I(9, 0, 12, 9));                /* delay: t4=9 */
    put(code, 7, I(9, 0, 12, 10));               /* skipped: t4=10 */
    put(code, 8, I(9, 0, 8, 0x1000));            /* root function in t0 */
    put(code, 9, I(9, 0, 3, 60));                /* syscall number */
    put(code, 10, 12);                           /* syscall */
    put(code, 11, R(0, 2, 29, 0, 33));           /* move sp,v0 */
    put(code, 12, I(9, 0, 4, 0x2000));           /* heap start */
    put(code, 13, I(9, 0, 5, 0x1000));           /* heap size */
    put(code, 14, I(9, 0, 2, 0x1234));            /* v0 sentinel */
    put(code, 15, I(9, 0, 3, 61));               /* syscall number */
    put(code, 16, 12);                           /* syscall */
    put(code, 17, 13);                           /* break */

    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, ee_platform_syscall, &platform));
    cpu.gpr[4].lo = 0x2000;  /* gp */
    cpu.gpr[5].lo = 0x3000;  /* stack base */
    cpu.gpr[6].lo = 0x1000;  /* stack size */
    cpu.gpr[7].lo = 0x2000;  /* args block */
    cpu.gpr[8].lo = 0x1000;  /* root function */
    REQUIRE(ee_cpu_run(&cpu, 64) == EE_CPU_HALTED);
    REQUIRE(cpu.gpr[10].lo == 12 && cpu.gpr[12].lo == 9);
    uint32_t stored;
    REQUIRE(ee_memory_read_u32(&memory, 0x2000, &stored));
    REQUIRE(stored == 12);
    REQUIRE(platform.thread_ready && platform.thread_gp == 0x2000 &&
            platform.thread_stack == 0x3000 && platform.thread_stack_size == 0x1000 &&
            platform.thread_args == 0x2000 && platform.thread_root == 0x1000);
    REQUIRE(cpu.gpr[28].lo == 0x2000 && cpu.gpr[29].lo == 0x4000 &&
            cpu.gpr[31].lo == 0 && cpu.gpr[2].lo == 0x1234);
    REQUIRE(platform.heap_ready && platform.heap_start == 0x2000 &&
            platform.heap_end == 0x3000 && cpu.gpr[2].lo == 0x1234);

    /* Unsupported services are surfaced without advancing past the syscall. */
    memset(code, 0, sizeof code);
    put(code, 0, I(9, 0, 3, 100));
    put(code, 1, 12);
    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, ee_platform_syscall, &platform));
    REQUIRE(ee_cpu_run(&cpu, 4) == EE_CPU_SYSCALL_UNHANDLED);
    REQUIRE(cpu.syscall_number == 100 && cpu.pc == 0x1004 && cpu.steps == 2);
    REQUIRE(ee_cpu_run(&cpu, 4) == EE_CPU_SYSCALL_UNHANDLED && cpu.pc == 0x1004);

    /* Invalid stack mapping fails closed; it never fabricates a thread. */
    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, ee_platform_syscall, &platform));
    cpu.gpr[3].lo = 60;
    cpu.gpr[4].lo = 0x2000;
    cpu.gpr[5].lo = 0x3000;
    cpu.gpr[6].lo = 0x2000;
    REQUIRE(ee_platform_syscall(&platform, &cpu, 60) < 0);
    REQUIRE(platform.thread_stack_size == 0x1000);

    /* PMADDH is one MMI opcode used by stage-2 initialization. */
    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, NULL, NULL));
    memset(code, 0, sizeof code);
    put(code, 0, (28u << 26) | (8u << 21) | (9u << 16) |
                  (10u << 11) | (16u << 6) | 40u);
    put(code, 1, 13);
    cpu.gpr[8] = (EEValue128){UINT64_C(0x0003000200010000),
                              UINT64_C(0x0007000600050004)};
    cpu.gpr[9] = (EEValue128){UINT64_C(0x0001000100010001),
                              UINT64_C(0x0001000100010001)};
    REQUIRE(ee_cpu_run(&cpu, 4) == EE_CPU_HALTED);
    REQUIRE(cpu.gpr[10].lo == UINT64_C(0x0000000500000001) &&
            cpu.gpr[10].hi == UINT64_C(0x0000000d00000009));

    /* The CPU must fail closed on an unmapped fetch and unsupported opcode. */
    REQUIRE(ee_cpu_init(&cpu, &memory, 0x4000, NULL, NULL) == 0);
    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, NULL, NULL));
    put(code, 0, UINT32_C(0xffffffff));
    REQUIRE(ee_cpu_run(&cpu, 1) == EE_CPU_FAULT);
    REQUIRE(cpu.fault_pc == 0x1000 && cpu.instruction == UINT32_C(0xffffffff));

    REQUIRE(ee_cpu_init(&cpu, &memory, 0x1000, NULL, NULL));
    memset(code, 0, sizeof code);
    cpu.instruction_limit = 2;
    REQUIRE(ee_cpu_run(&cpu, 20) == EE_CPU_BUDGET && cpu.steps == 2);
    REQUIRE(ee_cpu_run(&cpu, 20) == EE_CPU_BUDGET && cpu.steps == 2);

    puts("PASS bounded EE integer execution, delay slots, caller-mapped memory, and startup services");
    return 0;
}
