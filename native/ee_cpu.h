#ifndef RDR_EE_CPU_H
#define RDR_EE_CPU_H

#include "ee_memory.h"

#include <stdint.h>

typedef struct {
    uint64_t lo, hi;
} EEValue128;

typedef struct EECpu EECpu;
typedef int (*EECpuSyscall)(void *context, EECpu *cpu, uint32_t number);

enum { EE_CPU_DEFAULT_LIMIT = 10000000 };

typedef enum {
    EE_CPU_BUDGET = 0,
    EE_CPU_SYSCALL_UNHANDLED,
    EE_CPU_HALTED,
    EE_CPU_FAULT
} EECpuResult;

struct EECpu {
    EEMemory *memory;
    EEValue128 gpr[32];
    uint64_t hi, lo, hi1, lo1;
    uint32_t pc, next_pc, instruction, fault_pc, syscall_number;
    uint32_t steps, instruction_limit, sa_control;
    uint32_t fpr[32], fcr31, fpu_acc, cop0[32];
    uint8_t delay_slot, halted, faulted;
    EECpuSyscall syscall;
    void *syscall_context;
};

/* Caller owns memory and syscall_context. The EE PC and addresses are 32-bit;
   unsupported R5900 instructions stop with EE_CPU_FAULT. */
int ee_cpu_init(EECpu *cpu, EEMemory *memory, uint32_t entry,
                EECpuSyscall syscall, void *syscall_context);
EECpuResult ee_cpu_run(EECpu *cpu, uint32_t instruction_budget);

/* Small, single-main-thread PS2 startup service boundary. It does not create
   host threads, allocate guest RAM, or invent results for other syscalls. */
typedef struct {
    EEMemory *memory;
    uint32_t thread_gp, thread_stack, thread_stack_size;
    uint32_t thread_args, thread_root;
    uint32_t heap_start, heap_end;
    uint32_t thread_ready, heap_ready;
} EEPlatform;

int ee_platform_init(EEPlatform *platform, EEMemory *memory);
int ee_platform_syscall(void *context, EECpu *cpu, uint32_t number);

#endif
