# Z.ai EE CPU Audit — RDR04 Phase 0

**Scope:** `native/ee_cpu.c`, `native/ee_cpu.h`, `native/ee_memory.c`, `native/ee_memory.h`, `native/loader.c`, `native/loader.h` at commit `4122ecee729c2fa83d81f9636388c507d67f8562` (branch `main`).
**Method:** full static inspection of `native/ee_cpu.c` (530 lines) and `native/ee_memory.c` (115 lines); the loader was reviewed for interaction only (it does not use the EE CPU). Where a finding could be exercised, it was confirmed by executing a probe against a host build (GCC 14.2, x86-64 Linux) — these are marked **EXECUTED**. Nothing here was run on a PS2, PCSX2 or an Android device, and no R5900 manual was available, so hardware semantics are cited only from the MIPS architecture that the R5900 derives from and are marked as needing external evidence where the R5900 could differ.

Line numbers refer to `native/ee_cpu.c` unless another file is named.

---

## 1. Execution model (as implemented)

| Element | Location | Behaviour |
|---|---|---|
| Entry validation | `ee_cpu_init` L102–114 | Rejects null `cpu`/`memory`, an entry outside a region, or a misaligned entry (returns 0, leaves `*cpu` untouched). On success zeroes the whole struct, sets `pc = entry`, `next_pc = entry + 4`, `instruction_limit = 10,000,000`. |
| Run guards | `ee_cpu_run` L131–134 | Null `cpu`/`memory` or `faulted` → `EE_CPU_FAULT` without executing; `halted` → `EE_CPU_HALTED`. Both conditions are sticky. |
| Budget loop | L136–138 | `for (spent = 0; spent < budget; ++spent)`; budget 0 executes nothing. Before every fetch `steps >= instruction_limit` → `EE_CPU_BUDGET` (the lifetime limit is checked before, not after, the limit-th instruction). |
| Fetch | L139–141 | Misaligned or unmapped PC → `fail(cpu, pc, 0)`: `fault_pc = pc`, `instruction = 0`, no step charged. |
| Step accounting | L142–143 | `instruction` and `++steps` are updated before decode, so a faulting instruction counts as executed. |
| Decode | L145–158 | `op, rs, rt, rd, sa, fn, imm`; `simm = (int16_t)imm`; `address = reg32(rs) + (uint32_t)simm` (32-bit wraparound); `x = low32(gpr[rs])`, `y = low32(gpr[rt])`. |
| State update | L444–447 | `gpr[0]` forced to zero after every instruction; `pc = annul ? next_pc + 4 : next_pc`; `next_pc = after`; `delay_slot = branch`. |

**Delay-slot mechanics.** A branch at address *B* sets `after = target` and `branch = 1`. The next loop iteration executes the slot word at `pc = B + 4` with `next_pc = target` and `delay_slot = 1`; any instruction that re-enters the slot check faults. A not-taken ordinary branch also sets `branch = 1` (L276), so its slot word is a real delay slot — correct MIPS behaviour. A not-taken likely branch sets `annul = 1` and `after = next_pc + 8` (L273–275): the slot is skipped and the word after it is *not* a delay slot. Both properties are covered by `tests/zai_ee_control_flow.c` (scenarios `branch_in_slot_of_untaken_branch_faults`, `branch_after_annulled_likely_slot_is_legal`).

**Fault function.** `fail()` L95–100 sets `fault_pc`, `instruction`, `faulted = 1` and returns `EE_CPU_FAULT`. It does not roll back state the instruction already changed. See CD-02. A taken REGIMM link branch can also write `$ra` at L262 before the delay-slot check at L271.

---

## 2. Instruction inventory

Legend — **W**: operand width; **Ext**: extension of the written value (`sx32` = sign-extended to 64 bits with the upper half zero; `z64` = raw 64 bits, upper half zero); **Mem**: memory access; **B/DS**: branch/delay-slot behaviour; **Fault**: what makes it fault. "Prior tests" means `tests/ee_cpu.c` before this work; "New" means coverage added by the Z.ai suites.

### 2.1 SPECIAL (op = 0), L160–253

| fn | Instruction | Inputs → output | W / Ext | Mem | B/DS | Fault | Prior tests | New | Concerns |
|---|---|---|---|---|---|---|---|---|---|
| 0 | SLL | `rt << sa` → `rd` | 32 / sx32 | — | — | — | no | yes (8 + alias) | `rs` field ignored (IL-02) |
| 2 | SRL | `rt >> sa` logical | 32 / sx32 | — | — | — | no | yes | — |
| 3 | SRA | `rt >> sa` arithmetic | 32 / sx32 | — | — | — | no | yes | Impl-defined shift of negative (PR-02) |
| 4/6/7 | SLLV/SRLV/SRAV | shift count `rs & 31` | 32 / sx32 | — | — | — | no | yes (6 each) | — |
| 8 | JR | target `low32(rs)` | — | — | branch, slot follows | in a delay slot | no | yes | Target alignment is caught at fetch, not at JR |
| 9 | JALR | target `low32(rs)`; link `pc+8` → `rd` if `rd ≠ 0` | 64 / z64 | — | branch, slot follows | in a delay slot | no | yes (4) | Correctly reads target before writing `rd` when `rd == rs` |
| 10/11 | MOVZ/MOVN | if `y == 0` / `y ≠ 0`: 64-bit copy `rs → rd` | 64 / raw | — | — | — | no | yes (6 + alias) | Condition tests only low 32 bits (PD-05) |
| 12 | SYSCALL | 20-bit code field, or `$v1` if code = 0 | — | — | — | in a delay slot; callback < 0 | yes (60/61, 100) | yes (9) | See §3 PD-04, DM-03 |
| 13 | BREAK | halts; `pc` stays on the BREAK word | — | — | — | — | yes | yes (3) | Halts instead of raising an exception (IL-03) |
| 15 | SYNC | no-op | — | — | — | — | no | yes (implicit) | Any `sa` accepted |
| 16/18 | MFHI/MFLO | `hi`/`lo` → `rd` | 64 / raw | — | — | — | no | yes (8) | — |
| 17/19 | MTHI/MTLO | `low64(rs)` → `hi`/`lo` | 64 | — | — | — | no | yes (8) | — |
| 24 | MULT | `sx32(rs) × sx32(rt)`, 64-bit product → `lo`, `hi` | 64 | — | — | — | no | yes (8) | HI/LO zero-extended (PD-01) |
| 25 | MULTU | `rs × rt` unsigned | 64 | — | — | — | no | yes (8) | HI/LO zero-extended (PD-01) |
| 32 | ADD | signed 32-bit add → `rd` | 32 / sx32 | — | — | overflow | no | yes (8) | Fault, not exception (IL-03, DM-02) |
| 33 | ADDU | `x + y` | 32 / sx32 | — | — | — | yes | yes (10) | — |
| 34 | SUB | signed 32-bit subtract | 32 / sx32 | — | — | overflow | no | yes (8) | — |
| 35 | SUBU | `x − y` | 32 / sx32 | — | — | — | no | yes (10) | — |
| 36–39 | AND/OR/XOR/NOR | bitwise | 32 / sx32 | — | — | — | no | yes (20) | — |
| 42/43 | SLT/SLTU | signed / unsigned compare → 0/1 | 32 / sx32 | — | — | — | no | yes (16) | 32-bit compare only (PD-05) |
| 44/45 | DADD/DADDU | 64-bit add | 64 | — | — | overflow (DADD) | no | yes (16) | — |
| 46/47 | DSUB/DSUBU | 64-bit subtract | 64 | — | — | overflow (DSUB) | no | yes (16) | — |
| 56/58/59 | DSLL/DSRL/DSRA | `rt << / >> sa` | 64 | — | — | — | no | yes (18) | — |
| 60/62/63 | DSLL32/DSRL32/DSRA32 | shift by `sa + 32` | 64 | — | — | — | no | yes (18) | Shift ≤ 63 by construction |
| other | — | fault | | | | unsupported | yes (0xFFFFFFFF) | yes | Includes SSNOP-like words only if fn ≠ 0; `0x00000040` is `SLL $0,$0,1` and executes as a NOP |

Unsupported SPECIAL encodings include DIV/DIVU (fn 26/27) and DSLLV/DSRLV/DSRAV (fn 20/22/23).

### 2.2 REGIMM (op = 1), L254–277

| rt | Instruction | Behaviour | Prior tests | New | Concerns |
|---|---|---|---|---|---|
| 0 | BLTZ | taken if `sx32(rs) < 0` | no | yes | Low 32 bits only (PD-05) |
| 1 | BGEZ | taken if `sx32(rs) ≥ 0` | no | yes | — |
| 16/17 | BLTZAL/BGEZAL | as above; link `pc+8` → `$ra` **only when taken** | no | yes (6) | PD-02 |
| 24/25 | MTSAB/MTSAH | requires `low32(gpr[rs]) == 0` and `imm == 0`; writes `sa_control = 0` | no | yes (14) | CD-02 |
| other | — | fault (includes BLTZALL/BGEZALL rt 18/19 and MIPS32r2 codes) | no | yes (4) | — |

### 2.3 Branches and jumps

| op | Instruction | Taken when | Target | Not taken | Prior | New | Concerns |
|---|---|---|---|---|---|---|---|
| 4 / 20 | BEQ / BEQL | `x == y` | `next_pc + (simm << 2)` | BEQ: slot executes; BEQL: slot annulled | yes (BEQ taken) | yes (4 + offsets) | Low 32 bits only |
| 5 / 21 | BNE / BNEL | `x != y` | same | same | no | yes (4) | — |
| 6 | BLEZ | `sx32(rs) ≤ 0` | same | slot executes | no | yes (3) | `rt` field ignored |
| 7 | BGTZ | `sx32(rs) > 0` | same | slot executes | no | yes (3) | `rt` field ignored |
| 2 / 3 | J / JAL | always | `(pc + 4) & 0xF0000000 \| index << 2` | — | no | yes (4) | JAL always writes `$ra = pc + 8` |

Delay-slot rule L271: any of these in a delay slot faults with its own PC and word. Fault in a delay slot preserves `pc` (slot address), `next_pc` (pending target) and `delay_slot = 1`.

### 2.4 Immediate ALU (op 8–15), L283–293

| op | Instruction | Result | Fault | Prior | New |
|---|---|---|---|---|---|
| 8 | ADDI | `x + simm` signed | overflow | no | yes (36) |
| 9 | ADDIU | `x + simm` | — | yes | yes (36 + alias) |
| 10 | SLTI | `sx32(x) < simm` | — | no | yes (12) |
| 11 | SLTIU | `x < (uint32)simm` (immediate sign-extended, compared unsigned) | — | no | yes (12) |
| 12/13/14 | ANDI/ORI/XORI | zero-extended 16-bit immediate | — | no | yes (18) |
| 15 | LUI | `imm << 16` | — | no | yes (6) |

### 2.5 COP0 (op = 16), L294–303

| Encoding | Behaviour | New | Concerns |
|---|---|---|---|
| `0x42000038` (EI) | `cop0[12] \|= 1` | yes | Only sets the bit; no interrupt source (documented L296) |
| rs = 0 (MFC0) | `rt ← cop0[rd]`; `rd == 9` returns the live `steps` counter | yes (3) | Selector field ignored; stored Count is shadowed |
| rs = 4 (MTC0) | `cop0[rd] ← x` | yes (2) | **Reads `$4`, not `$rt` (CD-01)** |
| other | fault (ERET, DI, CO-format) | yes (3) | — |

### 2.6 COP1 (op = 17), L304–354

| Encoding | Behaviour | New | Concerns |
|---|---|---|---|
| rs = 0 (MFC1) | `rt ← fpr[fs]`, sx32 | yes | — |
| rs = 4 (MTC1) | `fpr[fs] ← x` | yes | **Reads `$4`, not `$rt` (CD-01)** |
| rs = 6, fs = 31 (CTC1) | `fcr31 ← x` | yes | **Reads `$6`, not `$rt` (CD-01)**; all 32 bits written (IL-05) |
| rs = 8, rt 0–3 (BC1F/T/FL/TL) | branch on FCR31 bit 23 | yes (9) | — |
| rs = 16 (S format) | ADD/SUB/MUL/DIV (fn 0–3), ABS (5), MOV (6), NEG (7), fn 24/25/26 → `fpu_acc`, fn 28/29 → `fpr[fd]`, fn 30/31 → `fpu_acc`, C.EQ/C.LT/C.LE (50/52/54), CVT.W.S (36) | yes (40) | PD-03, PD-06, IL-06 |
| rs = 20 (W format) | CVT.S.W: `fpr[fd] ← (float)(int32)fpr[fs]`, any fn accepted | yes (4) | fn field ignored |
| CFC1 (rs = 2), SQRT.S, C.F, MAX.S, MIN.S | fault | partial | Coverage gaps for stage-2 code |

### 2.7 MMI (op = 28), L364–392

| Encoding | Behaviour | New |
|---|---|---|
| fn 16/17/18/19 | MFHI1/MTHI1/MFLO1/MTLO1 on `hi1`/`lo1` | yes (16) |
| fn 40, sa = 16 (PMADDH) | four signed 16-bit dot products → 128-bit `rd` (discarded when `rd = 0`) | yes (5) |
| other | fault | yes |

### 2.8 Loads and stores, L393–441

| op | Instruction | Alignment | Result | Prior | New |
|---|---|---|---|---|---|
| 30 / 31 | LQ / SQ | 16 | 128-bit copy of both halves | no | yes (6) |
| 32 / 36 | LB / LBU | 1 | sign- / zero-extended byte | no | yes (22) |
| 33 / 37 | LH / LHU | 2 | sign- / zero-extended halfword | no | yes (10) |
| 35 / 39 | LW / LWU | 4 | sign- / zero-extended word | no | yes (12) |
| 40 / 41 | SB / SH | 1 / 2 | low byte / halfword | no | yes (9) |
| 43 | SW | 4 | low word | yes | yes (8) |
| 49 / 57 | LWC1 / SWC1 | 4 | FPR ↔ word | no | yes (3) |
| 55 / 63 | LD / SD | 8 | 64-bit, never sign-extended | no | yes (12) |
| 48 / 56 | LL / SC | — | fault (no reservation mechanism) | no | yes |
| 26, 27, 34, 38, 42, 44–46 | LDL/LDR/LWL/LWR/SWL/SDL/SDR/SWR | — | fault (L359–363; SWL via L442) | no | partial |

Every access computes the guest address with 32-bit wraparound; a rejected access faults without writing a register or memory.

### 2.9 Platform services (`ee_platform_init`, `ee_platform_syscall`), L452–530

| Service | Acceptance rules | Effects | New |
|---|---|---|---|
| init L456–462 | null → 0 | zeroes the struct, stores the memory pointer | yes (4) |
| guard L489–490 | null platform/CPU/memory, or `cpu->memory != platform->memory` → −1 | none | yes (3) |
| 60 SetupThread L491–517 | `size ≠ 0`; `[stack, stack+size)` inside one region; nonzero `gp`/`args` need 1 mapped byte, `root` 4; aligned end `> stack` with its last byte mapped | records five values, `thread_ready = 1`; `$gp ← gp` **only if `gp ≠ 0`**; `$v0 ← 16-aligned end`; returns 1 | yes (22 + 3) |
| 61 SetupHeap L518–528 | `[start, start+size)` inside one region, or size `0xFFFFFFFF` = to the end of the containing region | records bounds, `heap_ready = 1`; **no register changes**; returns 1 | yes (17 + 3) |
| other L529 | — | returns 0 (unhandled) | yes (9 numbers) |

### 2.10 Memory layer (`native/ee_memory.c`)

| Function | Behaviour | Findings |
|---|---|---|
| `span_end` L5–10 | rejects spans beyond 2³² | — |
| `region_for` L12–32 | first region containing `[address, address+size)`; invalid descriptors skipped | — |
| `ee_memory_init` L34–53 | rejects null data, zero size, overflow, any pairwise overlap; leaves `*memory` untouched on failure | — |
| `ee_memory_map_ee` L55–65 | exact sizes required; descriptors written only on success | — |
| read/write L71–98 | validate, then byte-wise copy; `out`/`value` may be null only for size 0 | Zero-length span at a region's exclusive end is accepted (DM-MEM-01) |

No defect was found in the memory layer; `tests/zai_ee_memory_contract.c` passes 60 scenarios / 308 checks.

---

## 3. Findings

### CONFIRMED DEFECTS

**CD-01 — MTC0, MTC1 and CTC1 read the wrong general register.**
Location: `ee_cpu_run`, `x` is defined at L158 as the low 32 bits of `gpr[rs]`; it is used as the transfer source at L302 (`else if (rs == 4) cpu->cop0[rd] = x;`), L306 (`else if (rs == 4) cpu->fpr[rd] = x;`) and L307 (`else if (rs == 6 && rd == 31) cpu->fcr31 = x;`). Because those cases are selected by `rs` being 4 or 6, every MTC0/MTC1 copies `$4` and every CTC1 copies `$6`, regardless of the `rt` field that names the source register in the MIPS encoding. MFC0/MFC1 read `rt` correctly.
Evidence: **EXECUTED** — probe with `mtc1 $9,$12` (`$9 = 0x11111111`, `$4 = 0x22222222`) produced `fpr[12] = 0x22222222`; `ctc1 $9` produced `fcr31 = low32($6)`; `mtc0 $9,$12` produced `cop0[12] = 0x22222222`. The repository's own tests never exercise these three instructions, which is why the existing suite passes.
Impact: the transfer can produce an incorrect value when the source differs from `$4` or `$6`. Reaching syscall 64 does not establish that the preceding register state was correct.
Correction: use `y` (L158) in the three expressions. Regression: `characterized_cd01_*` scenarios in `tests/zai_ee_integer.c` and `tests/zai_ee_control_flow.c` pass under `-DZAI_EE_STRICT=1` once the correction is applied (**EXECUTED** on a patched copy), and the pinned variants then fail — the intended signal.

**CD-02 — MTSAB/MTSAH are rejected inside a delay slot, after applying their side effect.**
Location: REGIMM block L254–277. `rt = 24/25` is handled at L263–266 and writes `cpu->sa_control = 0` (L265); the branch-only check `if (cpu->delay_slot) return fail(cpu, pc, word);` at L271 then runs for *every* REGIMM encoding. MTSAB/MTSAH are not branches; on the R5900 they are legal in a delay slot.
Evidence: **EXECUTED** — scenario `characterized_cd02_mtsab_in_delay_slot`: a `beq` whose slot word is `mtsab $zero,0` returns `EE_CPU_FAULT` at the slot address with `sa_control` already cleared. A faulting instruction has therefore retired a write, which contradicts the fail-closed property every other faulting instruction in the file satisfies.
Correction: return from the `rt = 24/25` case (after its own validation) before the delay-slot check, as a non-branching instruction. Regression: the same scenario, strict variant.

**CD-03 — CVT.W.S on a NaN performs an undefined float-to-integer conversion.**
Location: L342–347. The guard `if (fs < -2147483648.0f || fs >= 2147483648.0f) return fail(...)` is false for every NaN (all comparisons false), so control reaches `cpu->fpr[fd] = (uint32_t)(int32_t)fs;` (L345). C11 6.3.1.4p1 makes that conversion undefined when the value cannot be represented.
Evidence: **EXECUTED** — with GCC `-fsanitize=float-cast-overflow` and input `0x7FC00000`: `ee_cpu.c:345:25: runtime error: nan is outside the range of representable values of type 'int'`; under Clang's UndefinedBehaviorSanitizer the same input aborts. Without a sanitizer the instruction "succeeds" with the host's conversion result (`0x80000000` on x86-64) and no fault. Infinities and out-of-range finite values are rejected correctly.
Correction: make the guard NaN-safe, e.g. `if (!(fs >= -2147483648.0f && fs < 2147483648.0f)) return fail(cpu, pc, word);`. Regression: add a `fpu_fault_case` for `F_QNAN` (the suite deliberately does not feed NaN to this instruction until the correction lands; the vector to add is given in the portability review).

### POTENTIAL DEFECTS (need R5900 confirmation)

**PD-01 — MULT/MULTU leave HI/LO zero-extended.** L203–204 and L209–210 assign `(uint32_t)product` to the 64-bit fields. MIPS64 specifies that the 32-bit halves are sign-extended into the 64-bit HI/LO. Observable through `mfhi`/`mflo` followed by 64-bit arithmetic. Evidence: **EXECUTED** — `mult` of −3 × 5 gives `hi = 0x00000000FFFFFFFF`; under strict expectations 7 of 8 `MULT`/`MULTU` vectors disagree (the eighth has a non-negative high half).

**PD-02 — BLTZAL/BGEZAL link only when taken.** L260–262: `if (take) set64(cpu, 31, ...)`. MIPS (through Release 5) writes the link register unconditionally. Evidence: **EXECUTED** — `characterized_pd02_*` scenarios.

**PD-03 — COP1 destination mapping (withdrawn at integration).** The [PCSX2 2.8.2 opcode table](https://github.com/PCSX2/pcsx2/blob/v2.8.2/pcsx2/R5900OpcodeTables.cpp#L630-L639) maps `0x1C`/`0x1D` to MADD.S/MSUB.S and `0x1E`/`0x1F` to MADDA.S/MSUBA.S. This agrees with the destination choices at L335–338. `0x24` is CVT.W.S. The table does not establish floating-point rounding parity.

**PD-04 — Retrying an unhandled syscall is charged as an executed instruction.** L143 increments `steps` before L190 returns `EE_CPU_SYSCALL_UNHANDLED` without advancing `pc`. Each `ee_cpu_run` call that re-encounters the syscall therefore adds one to `steps`, changes the value a later `mfc0 $x,$9` (Count) returns, and eventually turns the result into `EE_CPU_BUDGET` at the lifetime limit. This is an emulator-policy question rather than an architecture one; the team must decide whether polls should be free. Evidence: **EXECUTED** — `characterized_pd04_unhandled_syscall_retries_are_counted` and `guest_unhandled_syscall_preserves_pc`.

**PD-05 — Branches, MOVZ/MOVN and SLT/SLTI compare only the low 32 bits of 64-bit registers.** L258–270, L179–180, L232–233, L288–289. MIPS III specifies 64-bit comparison for BEQ/BNE/BLTZ/BGEZ/BLEZ/BGTZ. A register loaded with `ld`/`lq` whose upper half is not a sign-extension copy compares differently from hardware. Stage-2 bootstrap code may not produce such operands; the integer suite pins the 32-bit behaviour in the `*_hi_ignored` / `slt_upper32_ignored` vectors.

**PD-06 — CVT.W.S rounding and saturation.** L342–347 truncates representable input toward zero without consulting FCR31 and faults on out-of-range finite values. Confirm the target's rounding, saturation and flag behavior independently. See CD-03 for NaN.

### DOCUMENTATION MISMATCHES

- **DM-01** — EE_RUNTIME.md L34–36 says syscall 60 "sets `$gp` from `$a0`". L514 (`if (gp) set64(cpu, 28, gp);`) leaves `$gp` unchanged when `$a0 = 0`. Scenario `thread_zero_gp_args_root_accepted` pins the actual behaviour.
- **DM-02** — Arithmetic overflow (L215, L222–223, L236, L241, L285, L356) and finite out-of-range or infinite `CVT.W.S` inputs (L343–344) also fault. NaN bypasses this guard (CD-03).
- **DM-03** — `fault_pc` is set to the syscall's address for every syscall, including handled ones (L185), and `instruction` always holds the most recent word (L142). After a successful syscall `fault_pc ≠ 0` while `faulted = 0`, which is misleading for diagnostics. Pinned by `guest_setup_thread_then_move_sp`.
- **DM-MEM-01** — `ee_memory.h` L9–11 says a transfer "must fit wholly inside one registered region"; a zero-length read/write at a region's exclusive end address is accepted (`region_for`, L24–25, because `end == address`). Harmless, but it is the one place the wording and the code differ. Pinned by `contains_zero_size`.

### INTENTIONAL LIMITATIONS (documented or clearly deliberate)

- **IL-01** — 32-bit results are written sign-extended with the upper 64 bits cleared (`set32`, L81–84). Upper-half preservation on target hardware needs independent confirmation.
- **IL-02** — Lenient decoding: `rs` ignored for shifts (L162–167), `rt` ignored for BLEZ/BGTZ (L269–270), COP0 selector ignored (L301), COP1 W-format function ignored (L350–351), any `sa` accepted for SYNC (L196).
- **IL-03** — No exceptions: BREAK halts (L193–195), overflow and unsupported instructions fault. Documented in EE_RUNTIME.md L66–69.
- **IL-04** — Unaligned merges, LL/SC, ERET/DI, TLB and interrupts are absent (L359–363, L425–427, L303).
- **IL-05** — CTC1 writes all 32 FCR31 bits (L307); the real register has read-only bits, and arithmetic never sets cause/flag bits.
- **IL-06** — COP1 results are host-float: NaN payloads and invalid-operation results are not the EE's canonical NaN, and `acc ± fs*ft` depends on `-ffp-contract=off` (see the portability review P-04).

### REQUIRES EXTERNAL EVIDENCE

- Sign extension width of LB/LH/LW (to 64 bits here, L403/L409/L412) and the 64-bit copy semantics of MOVZ/MOVN.
- PD-01, PD-02 and PD-05 against the R5900 documentation or a PCSX2 capture.
- Whether `0x00000040` (`sll $0,$0,1`) has special semantics on the EE; it executes as a NOP here either way.

### Missing test coverage (before this work)

`tests/ee_cpu.c` exercised ADDIU, ADDU, SW, one taken BEQ, syscalls 60/61, BREAK, one unsupported word, one unmapped entry, the instruction limit, one direct rejected SetupThread call and one PMADDH vector. Every other row in §2 marked "no" under Prior tests had no coverage. The Z.ai suites add coverage for every implemented family; remaining gaps inside implemented families are noted in `ZAI_EE_VALIDATION_REPORT.md` §15.

---

## 4. Summary table

| ID | Category | Location | Evidence |
|---|---|---|---|
| CD-01 | Confirmed defect | L158, L302, L306, L307 | Executed probe + strict suites |
| CD-02 | Confirmed defect | L263–266, L271 | Executed scenario |
| CD-03 | Confirmed defect (undefined behaviour) | L343–345 | Executed under two sanitizers |
| PD-01 | Potential defect | L203–204, L209–210 | Executed, strict disagreement |
| PD-02 | Potential defect | L260–262 | Executed, strict disagreement |
| PD-03 | Withdrawn during review | L335–338 | PCSX2 2.8.2 opcode table |
| PD-04 | Potential defect (policy) | L143, L190 | Executed |
| PD-05 | Potential defect / external evidence | L179–180, L232–233, L258–270, L288–289 | Static + pinned vectors |
| PD-06 | Documented limitation | L342–347 | Executed |
| DM-01, DM-02, DM-03, DM-MEM-01 | Documentation mismatch | see above | Executed |
| IL-01 … IL-06 | Intentional limitation | see above | Static |
