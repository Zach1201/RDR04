# Z.ai EE Portability and C11 Correctness Review — RDR04 Phase 0

**Files:** `native/ee_cpu.c`, `native/ee_memory.c` at commit `4122ecee729c2fa83d81f9636388c507d67f8562`.
**Targets requested:** Windows x86-64, Linux x86-64, Android ARM64; Clang, GCC, Zig cc.
**Toolchains actually used in this review:** GCC 14.2.0 (x86-64 Linux) and the Clang-based compiler in Zig 0.17.1 (`zig cc`) targeting `x86_64-linux-gnu`, `x86_64-windows-gnu`, `aarch64-linux-gnu` and `aarch64-linux-android`. Android ARM64 and Windows builds were **compiled** (with `-Wall -Wextra -Werror`) but not executed: no device, emulator or Windows host was available. Every "expected result" below was observed unless marked otherwise.

All proposed corrections are suggestions for the main engineer; **no production file was modified**. Regression vectors named here already exist in the Z.ai suites or are specified so they can be added.

---

## P-01 — Undefined behaviour: float-to-integer conversion of NaN in CVT.W.S

1. **Location:** `native/ee_cpu.c` L342–347, `ee_cpu_run`, expression `cpu->fpr[fd] = (uint32_t)(int32_t)fs;` (L345), guarded by `if (fs < -2147483648.0f || fs >= 2147483648.0f) return fail(...)`.
2. **Explanation:** For NaN both comparisons are false, so the cast executes. C11 6.3.1.4p1: converting a real value that cannot be represented by the integer type is undefined behaviour. The same construction is valid for infinities and out-of-range finite values (rejected by the guard).
3. **Minimal reproduction:** load FPR 12 with `0x7FC00000`, execute `cvt.w.s $f10,$f12` (`0x460062A4`), build with `-fsanitize=float-cast-overflow` (GCC) or `-fsanitize=undefined` (Clang).
4. **Expected result:** a fail-closed `EE_CPU_FAULT` with `fault_pc` on the instruction. **Actual:** GCC prints `ee_cpu.c:345:25: runtime error: nan is outside the range of representable values of type 'int'`; Clang aborts. Unsanitized builds silently store the host's conversion result (`0x80000000` on x86-64; other values elsewhere), so the guest-visible result is compiler and target dependent.
5. **Proposed correction:** make the guard NaN-safe: `if (!(fs >= -2147483648.0f && fs < 2147483648.0f)) return fail(cpu, pc, word);`.
6. **Regression test:** in `tests/zai_ee_integer.c`, `section_fpu`, add `fpu_fault_case(r, "cvt_w_s_nan_faults", FPU_S(FPR_FT, FPR_FS, FPR_FD, 36), F_QNAN, FPU_POISON(FPR_FT));`. It must not be added before the correction, because the current code has undefined behaviour on that input.
7. **Confidence:** high (observed with two compilers).

## P-02 — Floating-point contraction changes COP1 accumulate results

1. **Location:** L335–338, expressions `fa + fs * ft` and `fa - fs * ft`; the repository relies on `-ffp-contract=off` (`CMakeLists.txt` L37, L45, L52 and every test target; `tools/validate_runtime.ps1` L8).
2. **Explanation:** C11 permits (6.5p8 / `FP_CONTRACT` on-by-default implementations) fusing `a + b * c` into a fused multiply-add, which rounds once instead of twice. On ARM64 (where FMA is a baseline instruction) and on x86-64 with `-march=haswell` this silently changes results.
3. **Minimal reproduction:** `fs = ft = 1 + 2^-12` (`0x3F800800`), `fpu_acc = -(1 + 2^-11)` (`0xBF801000`), function code 28. Compile `ee_cpu.c` with `-ffp-contract=fast`.
4. **Expected result:** with separate rounding the sum is exactly `+0.0` (`0x00000000`). **Actual under contraction:** `0x33800000` (2⁻²⁴), with both GCC and Clang.
5. **Proposed correction:** keep the flag, and add a defence in the source so a future build system cannot drop it: `#pragma STDC FP_CONTRACT OFF` at the top of `native/ee_cpu.c`. Splitting the expression into a named intermediate does not help — compilers contract through it under `-ffp-contract=fast` — so the pragma is the reliable option.
6. **Regression test:** `characterized_fn28_product_rounds_before_sum` and `characterized_fn30_product_rounds_before_sum` in `tests/zai_ee_integer.c`. **Executed:** they pass with the project flags and fail with `0x33800000` under `-ffp-contract=fast` on both compilers.
7. **Confidence:** high (observed).

## P-03 — Implementation-defined right shift of negative signed integers

1. **Location:** L164 `(uint32_t)(s32(b) >> sa)`, L167, L248 `(uint64_t)((int64_t)b >> sa)`, L251, L379–382 (`(int16_t)(rs_word >> shift)` — shift of an unsigned value, only the conversion is implementation-defined).
2. **Explanation:** C11 6.5.7p5 leaves `E1 >> E2` with negative `E1` implementation-defined for signed types. GCC, Clang and Zig cc (a Clang derivative) all define it as arithmetic shift; MSVC too, but MSVC is excluded by `CMakeLists.txt` L6–8.
3. **Minimal reproduction:** `dsra32 $t0,$t0,0` with `t0 = 0x8000000000000000` (vector `dsra32_min64`).
4. **Expected result:** `0xFFFFFFFF80000000` — observed on GCC and Zig cc for x86-64; the same instruction compiles to `ASR`/`SRA` on AArch64 (not executed).
5. **Proposed correction:** optional, for strict portability: shift in the unsigned type and sign-fill manually, e.g. `(uint64_t)b >> sa | (b >> 63 ? ~UINT64_C(0) << (64 - sa) : 0)` with `sa == 0` handled separately. Not recommended for this code base; a comment naming the reliance is enough.
6. **Regression test:** table vectors `sra_*`, `srav_*`, `dsra_*`, `dsra32_*` in `tests/zai_ee_integer.c`.
7. **Confidence:** high that the behaviour is benign on all requested toolchains.

## P-04 — Implementation-defined conversion to signed integer types

1. **Location:** L116–118 `s32()` (`(int32_t)(uint32_t)value`), L345 (`(int32_t)fs`), L379–382 (`(int16_t)(...)`), L403 (`(int8_t)byte`), L409 (`(int16_t)value`).
2. **Explanation:** C11 6.3.1.3p3: converting an out-of-range value to a signed type is implementation-defined (or raises a signal). All target compilers use two's complement wraparound; C23 makes it mandatory. On the listed platforms the conversion is `FCVTZS`/`cvtts2si`-independent and exact for the integer cases.
3. **Minimal reproduction:** `lb` of byte `0x80` (vector `lb_0x80_sign_extends`).
4. **Expected result:** `0xFFFFFFFFFFFFFF80` — observed on GCC and Zig cc.
5. **Proposed correction:** none needed. The conversions at L403/L409 are the idiomatic way to sign-extend and are correct on every supported compiler.
6. **Regression test:** `lb_*`, `lh_*`, `lw_*` sign-extension vectors.
7. **Confidence:** high.

## P-05 — Reliance on IEEE 754 binary32 semantics without `__STDC_IEC_559__`

1. **Location:** L325–328 (`fs + ft`, `fs - ft`, `fs * ft`, `fs / ft`), L351 (`(float)(int32_t)`), L6–15 (`float_from_bits` / `float_to_bits`).
2. **Explanation:** The COP1 implementation assumes `float` is binary32 with round-to-nearest and gradual underflow, and that division by zero yields an infinity. That is true for all four toolchains with default flags, but none of them is checked and `-ffast-math` would break the code silently.
3. **Minimal reproduction:** `div.s` of 1.0 by 0.0 (vector `div_s_1_over_0_is_inf`).
4. **Expected result:** `0x7F800000` — observed.
5. **Proposed correction:** add a compile-time guard near the top of `ee_cpu.c`: `#if !defined(__STDC_IEC_559__) || FLT_EVAL_METHOD != 0` → `#error`, and a `static_assert(sizeof(float) == 4, ...)` (`_Static_assert` is C11).
6. **Regression test:** `div_s_1_over_0_is_inf`, `div_s_m1_over_0_is_ninf`, `mov_s_negzero_preserved`, `abs_s_negzero` in `tests/zai_ee_integer.c`.
7. **Confidence:** medium that the guard is worth adding; high that current builds are correct.

## P-06 — `FLT_EVAL_METHOD` on x86 (32-bit only)

1. **Location:** same expressions as P-05.
2. **Explanation:** With x87 evaluation (`FLT_EVAL_METHOD == 2`) intermediate results keep excess precision and `fa + fs * ft` can round differently even without contraction. Every requested target is 64-bit (SSE2 or AArch64), where `FLT_EVAL_METHOD == 0`.
3. **Reproduction / expected / correction / regression:** covered by the `#error` guard proposed in P-05. **Confidence:** high that this does not affect the requested targets.

## P-07 — Type punning through a union

1. **Location:** L6–15.
2. **Explanation:** Reading a different member of a union than was written is allowed in C (C11 6.5.2.3p3, footnote 95) and is the standard way to reinterpret float bits. It would be undefined if the file were ever compiled as C++.
3. **Reproduction:** `mtc1`/`mov.s`/`mfc1` round trip of `0x80000000` (vector `characterized_cd01_mtc1_mfc1_roundtrip_0x80000000`).
4. **Expected result:** bit patterns including `-0.0`, infinities, quiet NaNs and subnormals are preserved — observed.
5. **Proposed correction:** none; optionally add a comment "C only".
6. **Regression test:** the six `mtc1_mfc1_roundtrip` vectors.
7. **Confidence:** high.

## P-08 — Shift promotions

1. **Location:** L162–167 (`y << sa`, `y >> (x & 31u)`), L249–251 (`b << (sa + 32)`), L272/311 (`(uint32_t)simm << 2`), L293 (`imm << 16`).
2. **Explanation:** All left operands are `uint32_t`/`uint64_t`, so integer promotion cannot produce a signed overflow; all shift counts are provably below the width (`sa ≤ 31`, `x & 31`, `sa + 32 ≤ 63`, `i * 8 ≤ 56`). The code is correct. The hazard is maintenance only: if `imm` were ever narrowed to `uint16_t`, `imm << 16` would promote to `int` and `0x8000 << 16` would be undefined.
3. **Reproduction:** `lui` with immediate `0x8000` (vector `lui_min`).
4. **Expected result:** `0xFFFFFFFF80000000` — observed.
5. **Proposed correction:** none; keep `imm` as `uint32_t`.
6. **Regression test:** `lui_*`, `sll_*`, `dsll32_*` vectors.
7. **Confidence:** high.

## P-09 — Pointer alignment, strict aliasing and structure layout

1. **Location:** L39–79 (`write_u64`, `read_u64`, `read_value`, `write_value`) assemble values byte by byte; `struct EECpu` (`ee_cpu.h` L24–34) mixes `uint8_t` flags with `uint32_t` fields.
2. **Explanation:** No pointer is cast to a wider type, so there is no alignment or strict-aliasing exposure. `EECpu` contains padding after the three `uint8_t` members and a host pointer, so it must never be compared or hashed with `memcmp`; the repository's tests do not do so, and the Z.ai suites compare a field-by-field `Snapshot` instead. `EEValue128` is only ever exchanged as two `uint64_t`, never overlaid on guest memory.
3. **Reproduction:** `lq`/`sq` through the CPU (`lq_fills_both_halves`, `sq_writes_both_halves`).
4. **Expected result:** little-endian bytes in the guest region regardless of host endianness — observed on x86-64.
5. **Proposed correction:** none.
6. **Regression test:** all load/store vectors and `compare_snapshots` in `tests/zai_ee_control_flow.c`.
7. **Confidence:** high.

## P-10 — Exact-width integer types

1. **Location:** `<stdint.h>` types throughout both files (`int8_t`, `int16_t`, `int32_t`, `int64_t`).
2. **Explanation:** C11 makes the exact-width signed types optional; all four toolchains provide them on all requested targets.
3. **Correction:** none. **Confidence:** high.

## P-11 — Compiler-warning compatibility

Both production files and all four Z.ai test files compile with `-std=c11 -Wall -Wextra -Werror -ffp-contract=off` under GCC 14.2 and Zig 0.17.1 (`zig cc`) for `x86_64-linux-gnu`, under `zig cc` for `x86_64-windows-gnu` (production and the two test files tried) and `aarch64-linux-gnu` (production and all four test files), and for `aarch64-linux-android` (production files only: the Zig wheel ships no Android libc headers, so the test files cannot be compiled for that target here; they are host-only by design). No warning was emitted in any of these builds. **Confidence:** high for the configurations exercised; the Android test build and Windows execution were not possible in this environment.

## P-12 — C11 feature use that constrains compilers

Compound literals (`(EEValue128){...}` at L83, L88, L106), declarations inside `for` statements (L136) and mixed declarations and code (L187) are C99/C11 features; MSVC's C mode is excluded by `CMakeLists.txt` L6–8. Nothing in the two files uses compiler extensions (`__attribute__`, `__builtin`, `#pragma pack`). **Confidence:** high.

## P-13 — Endianness assumptions

`ee_memory.c` L100–115 and `ee_cpu.c` L39–79 assemble multi-byte values from explicit byte indices; there is no host-word load or store of guest data anywhere in the two files. Little-endian guest order is therefore independent of the host. The Z.ai memory suite verifies this with raw byte comparisons (`write_u32_is_little_endian`, `top_region_full_access`). **Confidence:** high.

---

## Summary

| ID | Severity | Status on requested toolchains | Correction proposed |
|---|---|---|---|
| P-01 | Undefined behaviour (NaN input) | Misbehaves everywhere; result target dependent | Yes — NaN-safe range guard |
| P-02 | Build-flag dependent | Correct only with `-ffp-contract=off` | Yes — `#pragma STDC FP_CONTRACT OFF` as a defence |
| P-03 | Implementation-defined, benign | Arithmetic shift on all four | Comment only |
| P-04 | Implementation-defined, benign | Two's complement on all four | None |
| P-05 / P-06 | Implicit IEEE 754 assumption | Holds on all requested targets | Optional `_Static_assert` / `#error` guard |
| P-07 … P-13 | No issue | Verified by compilation and execution where possible | None |

Only P-01 is a correctness defect in the current build configuration. P-02 is a latent risk that the Z.ai integer suite now detects.
