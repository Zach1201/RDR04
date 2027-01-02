/* Private local-ISO integration check. Never writes or transfers guest data. */
#include "ee_cpu.h"
#include "loader.h"

#include <stdio.h>
#include <stdlib.h>

static LoaderScratch loader_scratch;
static uint8_t ram[EE_RAM_BYTES];
static uint8_t scratchpad[EE_SCRATCHPAD_BYTES];

typedef struct {
    FILE *file;
} IsoFile;

typedef struct {
    EEPlatform *platform;
    uint32_t setup_thread_calls, setup_heap_calls, last_syscall;
} SyscallTrace;

static int read_iso(void *state, uint64_t offset, uint8_t *out, uint32_t size) {
    IsoFile *iso = (IsoFile *)state;
    if (offset > INT64_MAX || _fseeki64(iso->file, (int64_t)offset, SEEK_SET) ||
        fread(out, 1, size, iso->file) != size)
        return 0;
    return 1;
}

static int trace_syscall(void *context, EECpu *cpu, uint32_t number) {
    SyscallTrace *trace = (SyscallTrace *)context;
    trace->last_syscall = number;
    if (number == 60) ++trace->setup_thread_calls;
    if (number == 61) ++trace->setup_heap_calls;
    return ee_platform_syscall(trace->platform, cpu, number);
}

#define REQUIRE(condition) do { \
    if (!(condition)) { fprintf(stderr, "EE boot boundary failed: %d\n", __LINE__); \
                        return 1; } \
} while (0)

int main(int argc, char **argv) {
    REQUIRE(argc == 2);
    IsoFile iso = {fopen(argv[1], "rb")};
    REQUIRE(iso.file && !_fseeki64(iso.file, 0, SEEK_END));
    int64_t file_size = _ftelli64(iso.file);
    REQUIRE(file_size > 0);
    Disc disc = {&iso, (uint64_t)file_size, read_iso};
    BootImage image;
    REQUIRE(load_boot_image(&disc, &loader_scratch, &image));
    REQUIRE(!fclose(iso.file));

    BootRequest request;
    REQUIRE(prepare_boot_memory(&image, ram, sizeof ram, &request));
    REQUIRE(boot_setupthread_request_valid(&request));

    EEMemoryRegion regions[2];
    EEMemory memory;
    EEPlatform platform;
    EECpu cpu;
    REQUIRE(ee_memory_map_ee(&memory, regions, ram, sizeof ram,
                             scratchpad, sizeof scratchpad));
    REQUIRE(ee_platform_init(&platform, &memory));
    SyscallTrace trace = {&platform, 0, 0, 0};
    REQUIRE(ee_cpu_init(&cpu, &memory, image.entry, trace_syscall, &trace));
    EECpuResult result = ee_cpu_run(&cpu, cpu.instruction_limit);
    if (result != EE_CPU_SYSCALL_UNHANDLED) {
        fprintf(stderr, "EE stopped: result=%d pc=0x%08x instruction=0x%08x syscall=%u steps=%u\n",
                result, cpu.fault_pc, cpu.instruction, cpu.syscall_number, cpu.steps);
        return 1;
    }
    REQUIRE(trace.setup_thread_calls == 1 && trace.setup_heap_calls == 1);
    REQUIRE(platform.thread_ready && platform.heap_ready);
    REQUIRE(platform.thread_gp == request.gp &&
            platform.thread_stack == request.args[1] &&
            platform.thread_stack_size == request.args[2] &&
            platform.thread_args == request.args[3] &&
            platform.thread_root == request.args[4]);
    REQUIRE(platform.heap_start >= 0x0054a000 &&
            platform.heap_end > platform.heap_start &&
            platform.heap_end <= EE_RAM_BYTES);
    REQUIRE(cpu.syscall_number == trace.last_syscall && trace.last_syscall != 60 &&
            trace.last_syscall != 61);
    printf("PASS private stage-2 entered EE core, handled SetupThread/SetupHeap, "
           "then stopped fail-closed at syscall %u (pc=0x%08x, %u instructions)\n",
           trace.last_syscall, cpu.fault_pc, cpu.steps);
    return 0;
}
