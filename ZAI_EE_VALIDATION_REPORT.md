# Z.ai EE Validation Report — RDR04 Phase 0

**Repository:** `Zach1201/RDR04`, branch `main`, starting commit `4122ecee729c2fa83d81f9636388c507d67f8562`
**Date:** 2027-01-02
**Companion documents:** [CPU audit](ZAI_EE_CPU_AUDIT.md), [C11 portability review](ZAI_EE_PORTABILITY_REVIEW.md), [integrated CMake targets](CMakeLists.txt).

## Windows integration review — January 2, 2027

The original Linux results below are Z.ai's report. During integration on Windows x86-64, Zig 0.14.1 and CMake 4.5.2 produced these independent results:

- Default Release build: **13/13 ISO-free CTests passed**. The four new suites passed **787 scenarios / 43,259 checks**. They also passed separate builds with undefined-behavior checks enabled.
- Optional `-DZAI_EE_STRICT=ON`: **11/13 CTests passed**. Integer reported 30 mismatches and control flow reported 6, covering CD-01, CD-02, PD-01 and PD-02. Some alternatives still need target evidence. Memory and services passed. The strict CD-02 expectation was corrected to four executed words (branch, slot, target, BREAK).
- A separate `CVT.W.S` probe using `0x460062A4` and `fpr[12] = 0x7FC00000` trapped with `-fsanitize=float-cast-overflow -fsanitize-trap=all`. The unchecked build wrote `0x80000000`. CD-03 remains open.
- Review of the PCSX2 2.8.2 opcode table withdrew PD-03. No production code, syscall handling, Android targets or default test expectations changed.

The original `ZAI_EE_CMAKE.patch` was integrated into CMake with a test-only strict option. No manual patch application is needed.

Throughout this report, four evidence categories are kept separate:

| Label | Meaning |
|---|---|
| **REPOSITORY-REPORTED** | Behaviour the project's own documentation reports (e.g. the 1,076,083-instruction stage-2 run). Not re-run here: it needs the private ISO. |
| **STATIC INSPECTION** | Conclusions drawn by reading the source at the starting commit. |
| **SYNTHETIC EXPECTATION** | Expected values authored for the new suites, derived independently from MIPS/C11 semantics (not copied from the implementation). |
| **EXECUTED (THIS ENVIRONMENT)** | Actually compiled and run here: GCC 14.2.0 on x86-64 Linux; the Clang-based `zig cc` from Zig 0.17.1; CMake 4.5.2 / CTest. **Not** run: Windows hosts, Android devices or emulators, PCSX2, the private ISO, GitHub Actions. |

The brief asked for tests to be marked **AUTHORED — NOT EXECUTED** if they could not be run. They could be run, on two compilers for x86-64 Linux, so the status of every suite is **AUTHORED — EXECUTED (host x86-64 Linux)**; the limits of that execution are listed in §15.

---

## 1. Executive summary

Four standalone C11 regression executables were authored for the bounded EE runtime: integer and register-file tests, control-flow and execution-state tests, a memory-contract suite and a startup-service suite. Together they contain **787 scenarios and 43,259 individual checks**, all synthetic and ISO-free. All four pass against the unmodified starting commit under GCC and Clang, through the project's own CMake/CTest flow (14/14 tests in the `iso-free` label: the 10 existing Linux tests plus the 4 new ones).

The audit found **three confirmed defects**, each reproduced by execution:

1. `MTC0`, `MTC1` and `CTC1` transfer from the wrong general register ($4 or $6 instead of the encoded `rt`).
2. `MTSAB`/`MTSAH` are rejected in a delay slot — and only *after* they have applied their write, so a "faulting" instruction changes state.
3. `CVT.W.S` on a NaN performs an undefined float-to-integer conversion (reported by two sanitizers).

Five further questions remain: MULT/MULTU HI/LO extension, conditional BLTZAL/BGEZAL link, unhandled-syscall retry accounting, comparison width and CVT.W.S rounding. Default tests preserve the observed behavior. Strict mode substitutes alternative expectations for selected cases only.

The intentional stop at unsupported syscall 64 is untouched: no production file was modified and no service was added.

## 2. Files reviewed

`README.md`, `CHECKPOINT.md` (targeted), `PORT_PLAN.md` (targeted), `EE_RUNTIME.md`, `ANDROID_RUNTIME.md` (targeted), `HEADLESS_VALIDATION_REPORT.md`, `native/ee_cpu.c` (complete), `native/ee_cpu.h`, `native/ee_memory.c` (complete), `native/ee_memory.h`, `native/loader.c`, `native/loader.h`, `tests/ee_cpu.c`, `tests/ee_memory.c`, `tools/ee_boot_boundary_test.c`, `tools/boot_test.c`, `tests/native_api_contract.c` (conventions), `CMakeLists.txt`, `tools/validate_headless.ps1`, `tools/validate_runtime.ps1`, `android/diagnostics/bridge.c`, `.github/workflows/headless.yml`.

## 3. Files created

| File | Purpose | Size |
|---|---|---|
| `tests/zai_ee_integer.c` | Integer, register-file, load/store and COP1 register tests | 1,489 lines |
| `tests/zai_ee_control_flow.c` | Branches, jumps, delay slots, halt/fault/budget state, syscall mechanics, CP0, BC1, budget-schedule equivalence | 1,380 lines |
| `tests/zai_ee_memory_contract.c` | Sparse memory contract with canary-guarded backing arrays | 715 lines |
| `tests/zai_ee_services.c` | `ee_platform_init` / `ee_platform_syscall` for syscalls 60, 61 and unhandled numbers | 743 lines |
| `ZAI_EE_CPU_AUDIT.md` | Instruction inventory and findings | — |
| `ZAI_EE_PORTABILITY_REVIEW.md` | C11 portability concerns with corrections | — |
| `ZAI_EE_CMAKE.patch` | Registers the four executables | 12 added lines |
| `ZAI_EE_VALIDATION_REPORT.md` | This report | — |

No existing file is modified by the patch except `CMakeLists.txt` (additive). The production runtime is unchanged.

## 4. Test scenarios authored

| Suite | Scenarios | Checks | Of which table-driven |
|---|---|---|---|
| `rdr_zai_ee_integer` | 572 | 36,150 | 384 vectors (independent Python oracle, literals embedded) |
| `rdr_zai_ee_control_flow` | 95 | 3,437 | 18 branch + 4 link-branch + 9 BC1 cases via shared layouts |
| `rdr_zai_ee_memory_contract` | 60 | 308 | 60 individual scenarios sharing fixture helpers |
| `rdr_zai_ee_services` | 60 | 3,364 | 22 `thread_case` + 18 `heap_case` |
| **Total** | **787** | **43,259** | |

A scenario is one named case; a check is one comparison. Every failure prints `[scenario] field: expected …, actual …` and the run continues, so a single execution reports every mismatch. No check uses `assert()`; nothing disappears under `NDEBUG`. Exit status is 1 when any check fails.

Thirty scenarios are named `characterized_*`: they pin a behaviour the audit flagged (IDs in `ZAI_EE_CPU_AUDIT.md`), so the suite passes on the reviewed commit while documenting the disagreement in code.

## 5. Instruction-family coverage matrix

"Prior" = covered by `tests/ee_cpu.c` before this work.

| Family | Prior | New suite | Notes |
|---|---|---|---|
| SLL/SRL/SRA/SLLV/SRLV/SRAV | no | integer (32 + aliasing) | shift-count masking, upper half ignored |
| JR / JALR | no | control flow (7) | `rd = 0`, `rd = rs`, misaligned and unmapped targets |
| MOVZ / MOVN | no | integer (6 + 2) | 64-bit copy, condition on low 32 bits |
| SYSCALL | 60/61, 100 | control flow (9), services (7) | code field, `$v1` fallback, callback 1/0/<0, delay-slot fault |
| BREAK | yes | control flow (3) | halt state, halt in delay slot, repeated calls |
| SYNC | no | — (not separately exercised) | executed only incidentally; see §15 |
| MFHI/MTHI/MFLO/MTLO | no | integer (16) | 64-bit values, rd = 0 |
| MULT / MULTU | no | integer (16) | HI/LO expectations pinned (PD-01) |
| ADD/ADDU/SUB/SUBU | ADDU only | integer (40) | overflow faults |
| AND/OR/XOR/NOR | no | integer (20) | — |
| SLT/SLTU | no | integer (16) | 32-bit compare pinned (PD-05) |
| DADD/DADDU/DSUB/DSUBU | no | integer (34) | overflow faults |
| DSLL/DSRL/DSRA/…32 | no | integer (36 + aliasing) | — |
| BLTZ/BGEZ/BLTZAL/BGEZAL | no | control flow (5) | link pinned (PD-02) |
| MTSAB/MTSAH | no | integer (14), control flow (1) | delay-slot rejection pinned (CD-02) |
| BEQ/BNE/BLEZ/BGTZ | BEQ (taken) | control flow (14) | forward, backward loop, offset 0, rt ignored |
| BEQL/BNEL | no | control flow (4) | annulment |
| J / JAL | no | control flow (4) | target region, link |
| ADDI/ADDIU/SLTI/SLTIU/ANDI/ORI/XORI/LUI | ADDIU | integer (150) | sign- vs zero-extension of immediates |
| COP0 MFC0/MTC0/EI | no | control flow (6) | MTC0 source pinned (CD-01) |
| COP1 MFC1/MTC1/CTC1 | no | integer (11) | source pinned (CD-01) |
| COP1 BC1F/T/FL/TL | no | control flow (9) | — |
| COP1 arithmetic, ABS/MOV/NEG | no | integer (18) | exactly representable operands |
| COP1 accumulate fn 0x18–0x1F | no | integer (10) | destination mapping pinned (PD-03); contraction guard |
| COP1 CVT.S.W / CVT.W.S | no | integer (12) | rounding pinned (PD-06); NaN deliberately not fed (CD-03) |
| COP1 compares | no | integer (12) | +0/−0, NaN unordered, other FCR31 bits preserved |
| MMI MFHI1…MTLO1 | no | integer (16) | independence from HI/LO |
| PMADDH | 1 vector | integer (5) | mixed signs, rd = 0, rd = rs |
| LQ/SQ/LD/SD/LW/LWU/LH/LHU/LB/LBU | no | integer (66) | extension, endianness, alignment, region boundaries |
| SB/SH/SW | SW | integer (17) | rejected writes leave the whole region unchanged |
| LWC1/SWC1 | no | integer (3) | — |
| LL/SC, unaligned merges, unsupported encodings | 1 word | integer (12), control flow (6) | fail-closed |
| Budget / lifetime limit / zero budget | limit only | control flow (8) | — |
| Fetch boundaries / entry validation | 1 case | control flow (9) | — |

## 6. Memory-contract coverage matrix

| Area | Scenarios | Result |
|---|---|---|
| Empty configuration, null memory, null region array | 4 | pass |
| Invalid descriptors: null data, zero size, address overflow, one invalid among many | 5 | pass, `*memory` untouched |
| Overlaps: partial, identical, contained | 3 | rejected |
| Adjacent and unsorted regions | 2 | accepted; transfers still may not span adjacent regions |
| Region ending at 2³², single-byte region at 0 | 2 | accepted |
| `contains`: first/last address, exact end, one past, zero size (inside, at exclusive end, outside, at top of address space), huge sizes | 9 | pass (zero-size-at-end pinned, DM-MEM-01) |
| Little-endian `read_u32`/`write_u32`, odd sizes, exactly filling a region | 4 | pass |
| Null `out`/`value` with size 0 and > 0 | 3 | as documented |
| Rejected writes (5 shapes) and rejected reads (4 shapes) | 2 scenarios, 13 checks | destination buffer and region byte-identical |
| Read-only expectation of reads, in-place read | 2 | pass |
| Address wraparound (size 0xFFFFFFFF, top of address space) | 2 | rejected |
| No alignment requirement in the memory layer | 1 | pinned |
| Independent instances; instances sharing one backing array | 2 | pass |
| `ee_memory_map_ee`: sizes, RAM/scratchpad boundaries, unmapped peripherals and KSEG aliases, wrong sizes, null pointers, descriptor preservation | 8 | pass |
| Caller-owned descriptors mutated after init | 2 | invalid descriptor skipped without dereference |

## 7. Startup-service coverage matrix

| Area | Scenarios | Result |
|---|---|---|
| `ee_platform_init`: null platform, null memory, valid, reinitialization clears state, independent instances | 5 | pass |
| Callback guards: null context, null CPU, platform without memory, CPU bound to another memory | 4 | return −1, state preserved |
| SetupThread valid: basic, end rounded down to 16, already aligned, at region end, in scratchpad, root needing 4 bytes, zero gp/args/root, near region end | 9 | `$v0` = aligned end, `$gp` set only when `gp ≠ 0` (DM-01), no other register changes |
| SetupThread invalid: size 0, too small to align, unmapped, crossing region end, crossing a gap, wrapping, end overflow, stack at region end | 8 | −1, platform and CPU unchanged |
| SetupThread invalid pointers: gp, args, root unmapped, root short of 4 bytes, gp at region end | 5 | −1 |
| SetupThread second request replaces the first | 1 | pass |
| SetupHeap valid: basic, partial, whole region, one byte, in stack region, in scratchpad, sentinel (4 placements) | 10 | bounds recorded, no register changes |
| SetupHeap invalid: size 0, unmapped start, sentinel on unmapped start, crossing region end / gap (3 shapes), address overflow, start at region end | 8 | −1, state unchanged |
| Heap/thread record independence | 1 | pass |
| Unhandled numbers 0, 1, 59, 62, 63, 64, 65, 100, 0xFFFFF | 1 scenario, 9 checks | return 0, nothing synthesized, state preserved |
| Through the `SYSCALL` instruction: handled then continue, one instruction per syscall, rejected → fault at the syscall, unhandled preserves PC over three polls, callback replies 1/0/−1/−999, forwarding trace callback | 6 | pass (retry accounting pinned, PD-04) |
| Documented example on the full 32 MiB map | 1 scenario, 15 checks | stack top `0x01F80000`, heap end `0x02000000` |

Syscall 64 is **not** implemented anywhere in the suites; it appears only as one of the numbers that must be reported unhandled.

## 8. Confirmed correctness defects

| ID | Defect | Reproduced |
|---|---|---|
| CD-01 | `MTC0`/`MTC1`/`CTC1` read `$4`/`$6` instead of the `rt` register (`ee_cpu.c` L158 with L302, L306, L307) | Executed probe; strict suites |
| CD-02 | `MTSAB`/`MTSAH` fault in a delay slot after writing `sa_control` (L263–266, L271) | Executed scenario |
| CD-03 | `CVT.W.S` of NaN is undefined behaviour (L343–345) | Executed under GCC and Clang sanitizers |

Details, minimal reproductions and corrections: `ZAI_EE_CPU_AUDIT.md` §3 and `ZAI_EE_PORTABILITY_REVIEW.md` P-01.

## 9. Potential correctness concerns

PD-01 (MULT/MULTU HI/LO zero-extension), PD-02 (conditional link for BLTZAL/BGEZAL), PD-04 (unhandled-syscall retries counted as instructions), PD-05 (32-bit-only comparisons on 64-bit registers), PD-06 (CVT.W.S rounding and saturation), plus documentation mismatches DM-01 to DM-03 and DM-MEM-01. PD-03 was withdrawn at integration.

## 10. Unresolved hardware behaviour

Items needing independent R5900 evidence: sign extension of HI/LO after MULT (PD-01), unconditional link of BLTZAL/BGEZAL (PD-02), 64-bit vs 32-bit branch and MOVZ/MOVN comparisons (PD-05), FCR31 rounding in CVT.W.S and the canonical NaN (PD-06, IL-06), the sign-extension width of LB/LH/LW, and whether the upper GPR halves survive 32-bit writes (IL-01).

## 11. Missing evidence

- No execution on Windows, Android ARM64 hardware or an emulator, or with the Android NDK's Clang: the ARM64 and Windows builds were compiled with `zig cc` only.
- No PCSX2 or real-console reference values for the unresolved items in §10.
- The repository-reported 1,076,083-instruction stage-2 run was not reproduced (requires the private ISO).
- GitHub Actions were not run.

## 12. Recommended implementation priorities

1. **CD-01** — one-token fix in three expressions (`x` → `y`); high impact, low risk. Then build the suites with `-DZAI_EE_STRICT=1` and delete the `characterized_cd01_*` pins.
2. **CD-03** — NaN-safe guard in `CVT.W.S`; add the NaN fault vector from the portability review.
3. **CD-02** — let `MTSAB/MTSAH` complete before the delay-slot check; flip the `characterized_cd02_*` scenario to strict.
4. **PD-04 decision** — decide whether polling an unhandled syscall should be free; adjust the two pinned scenarios accordingly.
5. **P-02 defence** — `#pragma STDC FP_CONTRACT OFF` in `ee_cpu.c` so the COP1 accumulate path cannot silently change under a different build configuration.
6. Obtain R5900 evidence for PD-01, PD-02 and PD-05 before changing expectations.
7. Extend COP1 coverage (C.F, MAX.S/MIN.S, SQRT.S, CFC1) in the runtime workstream.

## 13. Exact commands for local compilation and validation

From the integrated repository root with a supported C compiler:

```sh
# Full host flow (what tools/validate_headless.ps1 -HostOnly does on Windows)
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release
cmake --build build-host -j
ctest --test-dir build-host -L iso-free --output-on-failure

# Only the four new suites
ctest --test-dir build-host -R rdr_zai_ee --output-on-failure
```

```sh
# Direct compilation without CMake (GCC or clang; zig cc works identically)
cc -std=c11 -Wall -Wextra -Werror -ffp-contract=off -O2 -Inative \
   native/ee_memory.c native/ee_cpu.c tests/zai_ee_integer.c -o zai_integer && ./zai_integer
cc -std=c11 -Wall -Wextra -Werror -ffp-contract=off -O2 -Inative \
   native/ee_memory.c native/ee_cpu.c tests/zai_ee_control_flow.c -o zai_control && ./zai_control
cc -std=c11 -Wall -Wextra -Werror -ffp-contract=off -O2 -Inative \
   native/ee_memory.c tests/zai_ee_memory_contract.c -o zai_memory && ./zai_memory
cc -std=c11 -Wall -Wextra -Werror -ffp-contract=off -O2 -Inative \
   native/ee_memory.c native/ee_cpu.c tests/zai_ee_services.c -o zai_services && ./zai_services

# Optional diagnostic mode: currently expected to fail two suites
cmake -S . -B build-strict -DZAI_EE_STRICT=ON && cmake --build build-strict -j
ctest --test-dir build-strict -R rdr_zai_ee --output-on-failure

```

## 14. Expected test outcomes

| Command | Expected (current commit, default build) | Observed here |
|---|---|---|
| `ctest -L iso-free` | 14/14 pass on Linux (13 on Windows: no `rdr_posix_disc`) | **EXECUTED:** 14/14 with GCC and with `zig cc`, via CMake 4.5.2 / Makefiles |
| `rdr_zai_ee_integer` | `PASS … 572 scenarios, 36150 checks, 0 failures` | EXECUTED, GCC −O2/−O0, Clang, ASan+UBSan |
| `rdr_zai_ee_control_flow` | `PASS … 95 scenarios, 3437 checks, 0 failures` | EXECUTED, same matrix |
| `rdr_zai_ee_memory_contract` | `PASS … 60 scenarios, 308 checks, 0 failures` | EXECUTED, same matrix |
| `rdr_zai_ee_services` | `PASS … 60 scenarios, 3364 checks, 0 failures` | EXECUTED, same matrix |
| `-DZAI_EE_STRICT=1` | integer: 30 checks fail in 17 scenarios; control flow: 6 checks fail in 4 scenarios; memory and services pass | EXECUTED, exactly as stated |
| After applying the CD-01 correction, strict build | the `characterized_cd01_*` scenarios pass | EXECUTED on a patched copy |
| Mutated runtime (`addu` off by one / delay-slot flag cleared / bounds off by one) | the matching suite fails | EXECUTED: 12, 101 and 34 failing checks |
| `-ffp-contract=fast` build | 2 contraction-guard vectors fail with `0x33800000` | EXECUTED, GCC and Clang |

Runtime is under 20 ms per suite; the CMake timeout of 120 s matches the existing EE tests.

## 15. Known limitations

- **AUTHORED — EXECUTED only on x86-64 Linux.** The AArch64 (`aarch64-linux-gnu`) builds of all four suites and the `aarch64-linux-android` / `x86_64-windows-gnu` builds of the production files compiled without warnings but were not executed. Test files could not be compiled for `aarch64-linux-android` here (no Android libc headers in the Zig wheel); they are host-only targets in CMake.
- Expected values for pinned scenarios describe the current implementation, not verified hardware; the `ZAI_EE_STRICT` alternative is provided only where the MIPS architecture is unambiguous.
- `SYNC` is the only implemented instruction without a dedicated scenario (it has no architectural effect to observe beyond "executes without fault", which several multi-instruction programs exercise only incidentally).
- NaN input to `CVT.W.S` is intentionally not exercised (CD-03); NaN arithmetic results are not checked bit-for-bit (IL-06).
- The expected values of the 384 table vectors were produced by an independent Python model of MIPS integer semantics; the model itself is not part of the deliverable, so a reviewer re-derives from the comments and MIPS definitions.

## 16. Suggested next testing milestones

1. Run the `iso-free` label on the GitHub Actions Windows runner once the patch is merged, to close the Windows execution gap.
2. Add a PCSX2-assisted differential harness for the unresolved items in §10 (single-instruction captures of MULT/MFHI, BLTZAL not taken, MADDA.S, BEQ on 64-bit operands).
3. Add vectors for the COP1 instructions that currently fault (C.F, MIN.S, MAX.S, SQRT.S, CFC1) as the runtime-expansion workstream implements them.
4. Add an ARM64 host run of the four suites to the Android validator (the suites already build for AArch64).
5. Extend `tools/validate_headless.ps1 -HostOnly` reporting to print the scenario/check counts of the new suites so count regressions are visible in CI logs.
