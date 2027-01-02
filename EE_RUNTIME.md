# Bounded PS2 EE execution boundary

This is a deliberately fail-closed execution slice, not a complete R5900
emulator or a game boot. `native/ee_cpu.c` executes the instruction subset listed
below from caller-owned EE memory. It enforces a 10,000,000-instruction default
lifetime limit; callers may lower `EECpu.instruction_limit`. An unsupported
instruction faults with its PC and word. An unsupported syscall returns
`EE_CPU_SYSCALL_UNHANDLED` without advancing past the syscall instruction.

## Memory ownership and map

`ee_memory_map_ee` registers exactly 32 MiB of caller-owned RDRAM at
`0x00000000` and 16 KiB of caller-owned EE scratchpad at `0x70000000`. The
caller also owns the region descriptors and keeps all three allocations alive
while the CPU runs. Transfers must fit within one registered region. Kernel
aliases, GS/VIF/DMA registers, and other MMIO are intentionally unmapped; there
is no implicit memory allocation, mirroring, or device behavior. The existing
8.25 MiB diagnostic `Runtime` buffer is not large enough for this EE map or the
recovered main-thread stack.

## Startup syscalls 60 and 61

The PS2SDK EE kernel API declares `SetupThread(gp, stack, stack_size, args,
root_func)` as returning a stack pointer, and `SetupHeap(heap_start, heap_size)`
as `void`. The SDK startup assembly loads syscall numbers 60 and 61 and moves
`SetupThread`'s `$v0` result to `$sp`. The EE syscall reference identifies
syscall 60 as RFU060 / the main-thread setup operation, and syscall 61 as
RFU061 / heap setup. These sources establish the ABI and use, but do not provide
a runnable reference implementation of the BIOS handler.

The bounded adapter therefore applies these explicit startup semantics:

- syscall 60 requires the complete explicit stack range and any nonzero `gp`,
  argument-block, and root-function pointers to be mapped. It records one logical
  EE main thread, sets `$gp` from `$a0`, and sets `$v0` to the 16-byte-aligned
  stack end. It preserves `$ra`; the `args` and `root_func` values are retained
  as metadata because the available API references do not specify their
  register-side effects. Guest code remains responsible for moving `$v0` to
  `$sp`. It does not create a host thread or schedule another EE thread.
- syscall 61 requires the requested heap interval to fit inside mapped EE RAM
  (or uses the containing region's end for size `0xffffffff`). It records those
  exact bounds only. It does not allocate memory or modify `$v0`, consistent
  with the SDK's `void` declaration.
- Invalid ranges fail the service and stop execution. Other syscall numbers are
  unsupported; no success code or return value is synthesized.

For the recovered request at `0x00100184`, the stack span is
`[0x01f60000, 0x01f80000)`, and the aligned stack top is `0x01f80000`. This is
consistent with the observed arguments and SDK startup pattern. The adapter
result is a reproducible contract for the host core, not a result captured from
the target BIOS or a PCSX2 execution. Treat exact handler details as pending
reference validation.

## Implemented instruction subset

The current core includes common MIPS integer ALU/immediate operations, integer
branches and jumps with delay slots, conditional branch-likely annulment, scalar
loads/stores, `LD`/`SD`, aligned `LQ`/`SQ`, selected CP0 operations and `EI`, and
a small scalar COP1 subset. The stage-2 bootstrap's `PMADDH`, `MFHI1`/`MTHI1`,
`MFLO1`/`MTLO1`, zero-valued `MTSAB`/`MTSAH`, `SYNC`, and floating accumulator
setup operations are also supported. Address checks and little-endian transfers use the
same sparse `EEMemory` API. `BREAK` halts the test guest. The tests cover
arithmetic, a taken branch delay slot, syscalls 60/61, invalid mappings, and
unsupported syscalls/opcodes.

This is not complete PS2 EE compatibility. R5900 MMI/VU instructions,
unaligned merge operations, exception/TLB behavior, asynchronous interrupts,
DMAC/GS/VIF devices, exact cycle timing, and verified audio/input/display/thread
services are absent. COP1 is host-float based and is not a bit-exact EE FPU.
No claim is made that the current subset can execute the entire recovered stage-2
image. The Android diagnostic APK invokes this CPU through the optional
read-only image trace in `android/diagnostics/bridge.c`. The public diagnostic
API still runs synthetic inputs separately.

## Current stop: syscall 64

The [PS2SDK syscall table](https://github.com/ps2dev/ps2sdk/blob/master/ee/kernel/include/syscallnr.h)
assigns `0x40` to `CreateSema`. The [kernel header](https://github.com/ps2dev/ps2sdk/blob/master/ee/kernel/include/kernel.h)
declares the `ee_sema_t` descriptor. Two independent PCSX2 boots recorded
the first call returning raw zero. This observation alone does not establish
ID allocation, persistent state or error handling. The current platform adapter
leaves this service unhandled. Both recorded Galaxy S22 runs stopped at the
same instruction count and PC as the host. See [the checkpoint](CHECKPOINT.md)
for the capture scope and local validation commands.

## Validation

`rdr_ee_memory` covers address bounds, little-endian transfer behavior, the
32-MiB RDRAM and scratchpad map, and unmapped MMIO rejection. `rdr_ee_cpu`
covers the bounded instruction and startup-service contract using synthetic
caller-owned memory. The opt-in `tools/validate_runtime.ps1 -PrivateBoot` path additionally boots the
private local ISO through the recovered loader, maps a full caller-owned EE
memory layout, and starts the actual stage-2 entry point. The current core
executes 1,076,083 stage-2 instructions, invokes the syscall-60 and syscall-61
adapters once each, and then stops at the first unsupported syscall, number 64
at `0x003cb224`. This is direct guest execution evidence through the startup
services, not a full boot: syscall 64 is deliberately not answered, and no
reference BIOS result, `main`, or game loop is claimed.
