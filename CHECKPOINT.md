# Project checkpoint

**Project:** Red Dead Revolver — native Android ARM64 port  
**Checkpoint date:** 2027-01-02

**Status:** The Verified Foundation is complete. Full end-to-end Phase 6
remains open. The host and Android diagnostic now execute the bounded EE
stage-2 path through the verified startup adapters, then stop fail-closed at
unsupported syscall 64. Neither provides a playable startup. A bound
read-only scene can drive scheduled motion.

## Z.ai EE test integration — 2027-01-02

The [Windows integration review](ZAI_EE_VALIDATION_REPORT.md) covers four new
host-only suites. All 13 default Windows CTests passed, including 787 new
scenarios. Optional strict expectations exposed 36 mismatches across two
suites. Register transfers, delay-slot handling and NaN conversion remain
open findings. This update leaves production code and the startup stop unchanged.

## PCSX2 syscall-64 reference capture — 2027-01-02

The required real PCSX2 capture is complete in
`analysis/syscall64-final-two-captures/`. Two clean boots of the legally owned
local ISO were run under isolated PCSX2 2.8.2 profiles with the normal physical
XInput/SDL controller mapping; no keyboard or controller input was sent. The
capture used exact EE execution breakpoints at `0x003CB224` and `0x003CB228`,
read-only PINE memory reads, and bounded debugger screenshots. No syscall-64
behavior was added to `native/ee_cpu.c`.

Both runs paused before the syscall at `PC=0x003CB224`, `next PC=0x003CB228`,
with `$v1=0x40`, `$ra=0x003D053C`, and therefore the active direct caller
`$ra-8=0x003D0534`. The caller instruction at `0x003D0534` is the captured
`jal 0x003CB220`, so this is a live caller identification rather than a static
guess. Both invocations reached `0x003CB228`, then single-stepped to
`0x003D053C`; both returned with raw `$v0=0` and `$v1=0`. The captures
alone do not classify the return. Subsequent [PS2SDK review](EE_RUNTIME.md#current-stop-syscall-64)
identifies syscall 64 as `CreateSema`. ID allocation and persistent guest
state still need verification. The native adapter continues to stop here.

The identical arguments in both runs were
`a0=0x01F7FD00`, `a1=0xFFFFFFFF`, `a2=0x8001A688`, `a3=0x00000001`, with
`sp=0x01F7FD00`. The bounded stack window
`[sp-0x40,sp+0x120)` and valid `a0` and KSEG0-aliased `a2` pointer dumps were
saved pre/post; no monitored memory bytes changed. Full 32-bit GPR snapshots,
CP0 count/status/cause/EPC, HI/LO, code windows, caller/return screenshots and
machine-readable JSON/CSV are saved per run. PCSX2 did not expose HI1/LO1 in
its EE register pane; those values remain explicitly unavailable. An empty
Threads pane is recorded but does not prove absence of thread/handle effects
outside the targeted ranges.

The short report is
`analysis/syscall64-capture-report.md`. Re-run its bounded validator with:

```powershell
py -3 -B tools/check_syscall64_capture.py `
  analysis/syscall64-final-two-captures
```

It passes both isolated captures. The reusable capture/validation scripts are
`tools/capture_syscall64.py` and `tools/check_syscall64_capture.py`. The
capture output remains private/ignored and contains no ISO copy. Do not join
this evidence with unrelated invocations, and do not implement syscall 64
until its contract is independently established.

## Android bounded EE milestone — 2027-01-02

The diagnostic APK now allocates caller-owned 32 MiB EE RAM plus 16 KiB
scratchpad, maps the decoded stage-2 image, and invokes the same bounded
interpreter used by the private host integration. It handles syscalls 60/61
through the explicit startup adapters and reports the first unsupported
platform syscall without fabricating a result. The APK was rebuilt, signed,
and passed its 16-KiB alignment/export checks. On the connected SM-S901B, a
real 2.34-GB ISO completed the same bounded path: 1,076,083 instructions,
syscall 60/61 handling, then syscall 64 at `0x003CB224`. The device log is
`analysis/diagnostics/device-ee-stage2.log`; the temporary ISO copy was removed
from the phone afterward.
The clean repeat in `analysis/diagnostics/device-ee-stage2-repeat.log` produced
the identical five startup/EE log records after timestamp and process-ID
normalization.

The same device also passed the formal launcher validator and Android NDK
device checks: static public-ABI smoke, public-ABI contract, and shared-library
smoke. Temporary test files were removed after execution.

## Android startup boundary and validation — 2027-01-02

**Outcome: the real game loop was not reached. The Android APK now has an
optional read-only local-image trace using the real native loader, but it stops
at the verified unsupported-service boundary rather than guessing an EE service.**

- `DiagnosticsActivity` offers an Android document picker for an explicitly
  selected local ISO. A worker passes its borrowed read-only descriptor through
  `PosixDisc`, calls `load_boot_image` and `prepare_boot_memory`, logs the
  resulting request, then the private APK bridge executes the bounded EE path.
  It does not write the selected image back to storage. `native/android_api.c`
  and the public ABI remain the synthetic diagnostic runtime; the loader bridge
  is private to the APK JNI library.
- The private host path reads the local ELF through bounded `Disc` reads,
  decodes the first-stage stub, and prepares the 4,497,384-byte stage-2 image
  at guest `0x00100000`. `prepare_boot_memory` verifies the initial stores and
  stops with the next PC/request at **`0x00100184`**, syscall 60 (`SetupThread`).
  The five guest arguments are `a0=0x00551FF0`, `a1=0x01F60000`,
  `a2=0x00020000`, `a3=0x0054A000`, `t0=0x001001F8`; this preparation API
  itself executes no syscall and observes no reply. The separate bounded EE
  integration below now executes the actual stage-2 entry on the host. The
  Android bounded path now reaches the same unsupported syscall-64 boundary as
  the host; **no game startup address has been proven on Android.**
- **Implemented host boundary:** `native/ee_memory.c` maps caller-owned 32 MiB
  EE RAM and 16 KiB scratchpad as bounded regions; it does not map hardware
  registers or aliases. `native/ee_cpu.c` is a bounded partial MIPS/R5900
  interpreter, with a 10,000,000-instruction default cap and fail-closed handling
  for unsupported instructions and syscalls. The 8.25 MiB diagnostic `Runtime`
  buffer remains a separate, insufficient allocation for the main-thread stack.
- **Startup services:** `ee_platform_syscall` implements the reviewed syscall-60
  startup adapter (gp, mapped stack, logical main-thread metadata, aligned stack
  top in `$v0`) and syscall-61 heap-bound registration. `SetupHeap` is treated as
  `void`, with no invented `$v0` result or allocator. The argument ABI and
  syscall purpose are supported by PS2SDK declarations/startup assembly and the
  EE syscall reference; no BIOS/PCSX2 execution has verified every handler side
  effect. See [`EE_RUNTIME.md`](EE_RUNTIME.md) for precise scope and assumptions.
- **Still unproven:** the request's `a1/a2` span is
  `[0x01F60000, 0x01F80000)`, consistent with a 128-KiB main-thread stack. The
  adapter computes aligned top `0x01F80000`; this host adapter result has not
  been compared with target hardware or a reference emulator. The private EE
  integration now runs the actual stage-2 code, handles syscalls 60/61, and
  reaches unsupported syscall 64 at `0x003CB224` after 1,076,083 instructions.
  It deliberately stops there; neither `main` nor the outer loop at `0x001005C8`
  has been reached or proven. The Android diagnostic now reaches the same
  bounded syscall-64 boundary; no Android game-loop address has been proven.
- **UNRESOLVED:** full R5900/MMI/VU, precise FPU/timing, exceptions and interrupts,
  GS/VIF/DMA and other platform services remain absent. The guest reaches its
  initialization code, but the side effects/dependencies of calls `0x003D0708`,
  `0x003CB4A0`, syscall 64 and later services are not reference-verified.
  Consequently game startup and any Android game-loop execution remain
  unproven. Continue only behind the bounded memory/instruction/syscall limits,
  adding services from observed contracts rather than fabricating success results.
- `tools/validate_runtime.ps1 -PrivateBoot` now runs a separate real-image EE
  integration after the existing byte-for-byte loader test. It proves execution
  through this adapter to the explicit unsupported syscall-64 boundary; it does
  not claim the syscall succeeded or start the rest of the game. The existing
  loader boundary regression remains available via
  `tools/validate_assets.ps1 -PrivateBoot`, which passed host and emulated-ARM64
  stage-2/SetupThread checks, including short-buffer and malformed-input
  rejection. The new boundary validator accepts only the exact recovered
  request and rejects corruption of each of its eight words on host and
  emulated ARM64. This verifies preparation only; it does not supply the syscall
  reply. On the connected SM-S901B (Android 16), the updated APK's packaged
  JNI runtime, contract, scheduled-scene, file, and malformed-image fail-closed
  checks passed twice via `app_process64`. Filtered startup logs are saved at
  `analysis/diagnostics/device-startup-boundary.log`; they prove Android entered
  the JNI loader and rejected the generated malformed image. With approval, the
  updated APK was installed over the existing package and its launcher displayed
  and resumed; no game image was transferred. Launcher evidence is in
  `analysis/diagnostics/device-updated-app.log`. Those startup-boundary checks
  used no valid game image; separately, the Jan 2 device run selected a real ISO
  and reached the same syscall-64 boundary. No Android game-loop address is
  proven.
- The locally built testable artifact is still the **diagnostic** APK, not a
  game APK: `analysis/diagnostics/rdr04-diagnostics-arm64.apk` (signed and
  16-KiB aligned offline). The local artifact verified on January 2 has SHA-256
  `F5B67A2ECE9C15238DF56F72A76AB1973BC91FF024EAF79308779E865FAB66C0`.
  The earlier recorded hash was
  `E1DBD041E3A33666E8CB8288F2935CEB97C5354AF6E8D06D9F69BDD1B0F34710`.
  The device logs do not establish which exact APK bytes ran on the phone.
  The diagnostic APK contains no private game data; its bounded trace executes through syscalls
  60/61 and stops at unsupported syscall 64. It is not a game-boot or playable
  APK.
- Validation on this checkpoint: serial `tools/validate_phase6.ps1` passed,
  including the private host loader/reference comparisons and 98 Python tests.
  The ISO-free headless suite passed 7/7 checks including the local NDK
  ARM64 cross-build. The January 2 Windows CTest rerun passed 9/9 tests,
  including `rdr_ee_cpu` and `rdr_ee_memory`. Android-validator offline tests passed 16/16,
  diagnostics-launcher offline tests 14/14, and headless/optional-capture
  PowerShell tests passed. The signed APK's package, payload and alignment
  checks passed offline. Device execution additionally passed the generated
  packaged JNI checks and diagnostics launcher only; it does not extend the
  game-startup evidence.

## Operator preference — PCSX2 input

- The user can use a physical controller.
- Do not configure, recommend, or rely on custom keyboard controls for PCSX2
  captures. Prefer the normal XInput/SDL controller mapping and a capture path
  that allows controller input.

## PS2 Developer Wiki — most useful sections for our project

Use the [PS2 Developer Wiki](https://www.psdevwiki.com/ps2/) for console
architecture, PS2SDK for service signatures and data structures, and PCSX2
captures to verify how the game uses them.

| Reference | Project use |
|---|---|
| [EE Syscalls](https://www.psdevwiki.com/ps2/EE_Syscalls) | Identify kernel services, including thread and semaphore operations. |
| [Emotion Engine](https://www.psdevwiki.com/ps2/Emotion_Engine) | Check CPU architecture and hardware quirks. |
| [Memory Map](https://www.psdevwiki.com/ps2/Memory_Map) | Trace RAM addresses, hardware registers, DMA and interrupts. |
| [Graphics Synthesizer](https://www.psdevwiki.com/ps2/Graphics_Synthesizer) | Understand the PS2 rendering hardware. |
| [SPU2](https://www.psdevwiki.com/ps2/SPU2) | Investigate audio processing. |
| [SIO2](https://www.psdevwiki.com/ps2/SIO2) | Trace controller and memory card communication. |
| [CDVD Commands](https://www.psdevwiki.com/ps2/CDVD_Commands) | Investigate disc access and asset loading. |

## Available analysis tooling

- Ghidra 12.2 is available locally at
  `C:\Users\Zach\Documents\Random\ghidra_12.2_PUBLIC`.
- It may be used for static caller/cross-reference analysis, but static
  findings must remain separate from the live PCSX2 evidence required to close
  the `002B7030` scheduling blocker.

## Phase 3 / Phase 4 closure review — 2027-01-01

Neither phase is closed. The `001005C8`/VBlank/submission cadence is proven
for the sampled NTSC scene, but no live caller or cadence for `002B7030` has
been identified. `002BC1F0` is a separate body-table `+0x0C` dispatch, while
`004589F8` is the gated per-entry object loop. The native ordered-schedule API
is still opt-in and the synthetic default is unchanged. No changing-scene
holder replay, multi-frame moving-body parity, verified nonzero force
producer, or physical collision response has been established. See
[the closure audit](analysis/phase3-phase4-closure-audit.md) and its focused
trace validator `tools/check_physics_trace.py`.

The checked image has two aligned `002B7030` table words and no direct jump
or call to it. Ghidra confirmed separate entry-body calls at `00456924`
and `00456E20`. `tools/validate_partial_body.ps1 -Arm64` matched nine
108-word results against interpreted EE instructions on Windows and emulated
ARM64. This covers five synthetic timing cases, with owner calls stubbed
and no contacts. `step_body_partial` is used only for offline replay.

The private controller run `physics-aik06_n0` ended at the no-card prompt.
Its eight startup stops contain zero complete outer intervals. The separate
menu control `physics-6zjxypr4` has four consecutive outer boundaries and
three holder-negative intervals. No gameplay timing follows from either run.
`tools/capture_physics.py --play` needs the physical pad for the no-save
route. The captured debugger panes and local calibration images stay private.
Future holder evidence must include the actual caller return and the
same receiver across changing-scene boundaries.

The next controller run `physics-4kikxa57` reached `002BB6A4` at tick
4344 with 22 registered objects, manager `00DCD0B0`, `s5=00DF1F20` and
`s2=00DF1FE0`. The debugger highlighted a different row, so the first
reader stopped before collecting EE memory. Both saved panes confirm the
binding return PC and RA after recalibration. This is a register observation
only. No body step or holder scheduling claim follows from it.

`physics-djsmsu7u` then captured 16 complete embedded bindings at
`002BB6A4` on ticks 2174, 2175, 2176 and 2190 under `00DCD0B0`.
Records 199 down to 184 had non-null bodies and matching holder links.
The next binding showed the previous record as group 1 head in all 15
comparisons. The regular walk excludes group 1. This explains how the
loading path can bind bodies while the sampled regular lists are empty.
These stops precede insertion and do not establish timed integration.

The same run captured 19 further bindings under `00DCB8B0`. Three
appeared in regular groups with matching body snapshots at tick 14122.
Stops 37–38 lack owner memory; never join observations across this gap.
Stops 39–93 verified 11 independent `00468B84 → 003EDD08 → 0049BB30`
chains on body `01494FE0`. All 22 `f12` panes matched the published delta.
The first observed tick difference was 33 fields and 555.33 ms of guest
time, with 100 ms passed to both methods. No outer breakpoint was recorded.
Stops 94–96 are an unfinished twelfth chain.

`tools/check_motion_capture.py analysis/physics-djsmsu7u --stops 39 93 --arm64`
matched 3,564 words per platform at producer output, derived entry and
wrapper return. The replay supplies the observed child return. All force
and torque words stayed zero. Only the maintenance counter changed.
The latest `--play --motion` plan skips repeated loading bindings and
records derived axes, counts and cap/reset calls for a bounded timing window.
The ordinary `+1A0=0` path now executes through the first service in
`step_derived_pre_service`. All 75 interpreted count cases passed.

The focused controller capture `physics-isx4h8q1` verified all 47 stops.
Four independent chains at ticks 11061–11064 showed linear count 0,
angular count 1, angular cap then reset. Stops 21/34/47 bracket two
intervals with one embedded step, two VBlanks, one submission and zero
`002B7030` stops each. The step used the clock sample visible at the
closing boundary. Count differences represent 16.52009 and 33.36412 ms.
This sample cannot establish a fixed rate.

The private `--integrated` replay computes the derived return and carries
the 108-word body forward across all four calls. Windows and emulated
ARM64 matched at producer output, derived entry, derived return and
wrapper return. Only `+1A8` changed. Ten additional interpreted fixtures
matched the projected displacement and 116 body words through reset.
Positive linear counts and rotations requiring `+50` remain unsupported.
The `--play --watch` plan filters `00468CF4` steps while keeping holder,
replacement and array stops. Never export it as a complete motion schedule.

`physics-3r62a2lx` stops 1–10 verify two replacements under `00DCB8B0`
at ticks 10243 and 11780. Both released embedded body `00DED660`, put
slot 181 at the free-list head and reused that slot with a null-body
external holder. The second stayed in group 43 and reused key 591, so
even a matching group, key, slot and object can hide a replacement.
Neither sequence reached `002B7030`. The player reported reaching
Chapter 5 later in the run; no individual stop has a verified chapter ID.
No more controller play is required for this comparison.
The launcher ended on a PINE disconnect (10054); offline verification
accepted the entire ten-stop log and 210 changed snapshots. Under
`00DCC0B0`, 26 snapshots at ticks 41245–41914 each contained 42 regular
embedded bodies. Matching addresses differed in group 228 times. These
are observations of membership, with no measured body motion or cadence.
The standalone suite passed 98 tests after adding `--walks`.

`analysis/phase6-angular.log` records the successful serial regression run
including the focused replay, 75 pre-service cases, ten angular cases
and 96 Python tests. The serial runner used the direct host smoke path.
After adding the cap-to-reset continuity check, the focused ARM64 replay
and all 97 Python tests passed separately.
`analysis/headless-angular.log` records all seven separate ISO-free checks,
including seven host CTests and the NDK r30 ARM64 cross-build. No device
was used.

## Phase 6 — physics and collision, 2027-01-01

- `runtime_tick_scheduled` accepts up to 256 ordered holder calls per frame.
  A supplied empty schedule skips the holder pass. `runtime_tick` retains
  its synthetic order. The public Android ABI is unchanged.
- In `analysis/body-s7kb96z1`, six verified PCSX2 stops at tick 3128 bracket
  three `003ED3B8` calls from the pool setup path (return `002B8A60`).
  Windows and emulated ARM64 reproduced all 108 words of each body at
  `00DCFCA0`, `00DCFF60` and `00DD0220` (1,296 bytes total). See
  [the replay command](README.md#private-per-body-comparison).
- The separate `analysis/scene-c84y__tf` run reached the `0031A814` control
  at tick 9000 without an earlier stop at `002B7030`, `003EDD1C`,
  `003EDE40`, `0049BB30` or `00468E54`. The live holder caller, frequency,
  integrated body states and downstream effect handler remain unverified.
- `scene_consume_result` matched all 136 state bytes of a captured query
  hit. The geometry suite also compares 216 generated cases with the local
  EE instructions and checks four invalid inputs. Separately, a bound scene
  can use `runtime_bind_impacts` to deactivate a hit item and dispatch its
  point through checked host callbacks. Damage, audio and particle behavior
  remain unknown.

The extended headless run passed 7/7 checks, including 7/7 Windows CTests,
the emulated ARM64 scene fixture and the Android NDK r30 cross-build.
The scheduling, impact and scene fixtures passed Windows undefined-behavior
checks. `analysis/phase6-physics-integrated.log` records a serial pass with
all 62 Python tests and four API recordings (28,492 sampled masks, 911,744
matching frame-stat bytes). No device was used for this pass.

## Phase 2 — live frame timing, 2026-12-31

The live timing milestone is complete for the sampled NTSC gameplay scene.
`analysis/cadence-o2q6yicr` captures ten successive `001005C8` calls and
nine complete intervals, each with two VBlanks and one graphics submission.
The same run without debugger stops recorded 164 consecutive clock intervals,
328 fields and 164 submissions (mean 33.3572 ms in guest time). See
[GAME_LOOP.md](GAME_LOOP.md#live-frame-timing--phase-2) for signal definitions,
offline replay and limits. Individual holder scheduling and Android frame
pacing remain open. No runtime timing constants changed.

## Phase 6 — runtime integration, 2026-12-31

The private Windows path reads the ISO via `Disc`, interprets the boot stub
in 144,359,306 steps and matches all 4,497,384 reference bytes. Stage-2
initialization maps the image, clears the global and quadword region, and
stops at `00100184` with the five `SetupThread` arguments. The subsequent
diagnostic frame uses the recovered image separately. The guest thread
return, heap and startup service sequence remain unresolved.

`native/scene.c` connects group mapping, checked pool reads, filtering,
local coordinates, mesh and nested capsule traversal, and final world-space
publication. The `scene-2v0qr7ex` replay passes through this code on Windows
and emulated ARM64: 25 sources, six mesh calls, third candidate, face 2189,
all 44 result bytes. A generated record head drives the two captured
19-child receivers; the observed outcomes were a miss and child index 3.
The independent `scene-c3oj5a9q` return has the same world ray and different
local coordinates. It lacks a paired pose. `scene-f_fnjtne` now checks
the clipped start, leaf `0116D500` and short budget at tick 3461.

Direct queries use caller filters. Scheduled motion selects the recovered
`00468D98` filters and spends its frame budget on the bound scene. The
ISO-free test exercises the one-shot clock override, two active items and
a forced hit that stops before deactivation with the default binding.
The public ABI keeps the synthetic sphere fixture. These checks do not
establish live holder cadence, mutable list/receiver side effects, damage
or effects. Selected unsupported arrays and unconfirmed repeat/retained-one
exits return errors. No new capture runs were used.

The offline APK adds a scheduled collision check and an activity-only
platform check. The latter uses generated input, a monotonic timer, offscreen
pixels, a silent PCM buffer, haptic effect construction on API 26+ and a
temporary cache file. Physical execution, rotation and resume are pending.
Real game rendering, audio, input timing, vibration and saves remain open.

**Validation:** `analysis/phase6-scene-integrated.log` records a serial pass
including the host boot comparison, ARM64 stage-2 memory comparison, native
scene replays, 48 Python tests and four recordings (28,492 sampled masks,
911,744 matching frame-stat bytes across Windows and emulated ARM64).
`analysis/phase6-scene-headless.log` records 7/7 checks, zero skips, 5/5
host CTests and the NDK r30 ARM64 cross-build. The scheduled fixture also
passed as a freestanding ARM64 executable. Windows undefined-behavior
sanitizer runs of the boot and scheduled fixtures passed. Offline launcher
tests passed 14/14 and Android validator tests passed 16/16.

`analysis/diagnostics/rdr04-diagnostics-arm64.apk` passed the offline
signature, payload, permission and 16 KiB alignment checks. SHA-256:
`466C8C6C3A523B7BE7986C6D8A9B5A5BBD3334F333CC12414FF0534D604CEC3E`.
No device was accessed or updated in this pass.

## Android ARM64 device validation (earlier build)

The physical Samsung Galaxy S22 (SM-S901B, Android 16, API 36, 4 KiB pages)
passed static and shared smoke tests plus the standalone API contract test.
The signed diagnostic APK passed offline 16 KiB library and ZIP alignment
checks. `py -3 -B tools/build_diagnostics_apk.py --run-on-device` passed runtime,
contract and read-only file checks twice through the APK's Java/JNI code on the
S22. ADB removed the temporary test copy. The standalone POSIX test also
confirmed that a short read leaves destination bytes untouched.

With explicit approval, `tools/validate_diagnostics_launcher.ps1 -Install`
installed the diagnostic APK and launched `DiagnosticsActivity`. Android
reported the activity resumed and focused, with `arm64-v8a` as the primary ABI.
The installed app remains on the phone. The on-screen button, the app's cache
directory, Linux-only sparse-file case and 16 KiB hardware remain unverified.
No game data was packaged or transferred. See `README.md` for reproduction.

## Phase 6 — collision and pose evidence

`scene-o8ybhq7a` records an accepted triangle at tick 3467. The checked
Windows and emulated ARM64 readers reproduce all nine result words for face
2189. This stop precedes the face-index store and final candidate decision.
The fixture joins grid queries, four consumer lists, local transforms and
one- or two-leaf triangle tests across all 16 masks. The 64 scenarios include
scripted calls. A separate nine-stop replay (`scene-2v0qr7ex`, tick 3465)
connects 25 recorded sources to six mesh calls, three with clipped entry.
Candidate three won with face 2189. All 44 caller bytes matched at return,
as did counter deltas for candidates 2–6. Six corruptions of the final
receiver and a missing root each rejected the query without publishing
the earlier hit. All six segments had equal
world and local coordinates; opaque scratch fields came from the capture.
The public diagnostic sphere proxy and Android ABI remain unchanged.

`scene-qdvpkuio` (tick 3463) independently checks the duplicated winning
face: seven leaves, 14 fresh tests, six duplicates and 44 matching bytes
before post-processing. `geometry_advance_leaf`, `geometry_walk_mesh` and
`geometry_query_receiver` now live in the native core. The sparse-memory
adapter and scripted query services remain fixtures. Two synthetic queries
exercise translated, rotated candidates with winner retention and replacement.
The owner-chain comparison checks 1,000 EE copy/inverse/composition sequences
and four rejection cases; frame scheduling remains open. See
`analysis/owner-scheduling-audit.md` for the two holder tables and gates.

The local EE visit loop passed 18 fresh marks and index publications plus
108 duplicate decisions. Seventeen synthetic mesh walks cover ties, late
failure, duplicate hits and misses, repeat cancellation and retained hits
on walker zero. The latter two exits still need direct live confirmation.

`scene-8_uvrzi8` verifies the paired lists using recorded links. The manual
logs have 63 ms median spacing, with 4,109, 4,198 and 8,412 missing counter values.
Their input replays establish cross-target determinism only. Live repeat
and retained-one exits, populated `+40/+50` lists and nonidentity live
transforms remain priorities before enabling runtime collision.

A bounded targeted `--enum-list 40` capture (`scene-ogis0gvh`) reached the
Chapter 1 manager but produced no secondary enumeration stop. Existing paired
captures directly show empty `+40/+50` outputs and empty `+44/+54` source heads
at their sampled ticks; they do not prove global pool absence. Copilot's
independent audit therefore leaves these categories and their runtime wiring
evidence-gated.

The private `--source-control-after 7480 --after 2020` run `scene-lv5gax64`
targeted the `+44/+54` source predicate calls themselves, including calls
that might reject before producing a `+40/+50` output. The first observed
pair was the `+20` control at tick 7480. Reviewed PCs `002BD988 → 002BD990`
showed source `00DCEDB8`, group 0, object `014FC070` and predicate result
one. The descriptor at row 2 selected index 154. The other two source heads
were empty across rows 2–83 at this stop. `tools/check_candidate.py` matches
the identity-pose overlap on EE, Windows and emulated ARM64. The post-filter
and final query return were outside this pair.

The bounded local capture `analysis/scene-c3oj5a9q` adds one live
nonidentity transformed-hit observation at tick 3598. The `002BF52C` query
frame has distinct world and local segment words, and the capture required a
nonzero returned candidate. This is one transformed observation, not general
transform coverage. New 300-second attempts for repeat-current,
repeat-previous, retained-one-on-zero, and populated `+40/+50` enumeration
stopped without a qualifying secondary debugger event (`scene-z5aits6e`,
`scene-f79fld7r`,
`scene-qdt_55r_`, `scene-39wx814s`, `scene-1bswe2b1`); those branches remain
open.
The widened `--traversal-exit open --after 3000` survey
`scene-zkgghh_6` also captured no secondary debugger stop.

The bounded `--pair-clip` capture `analysis/scene-f_fnjtne` paired the live
outside-entry path at `002ACBB4` with the selected-leaf return at `002ACC44`
at tick 3461. It published face 2189 and preserved the local/world segment
and caller result words. This adds one outside-entry observation but does not
close the broader entering-plane or triangle-contract gaps.

The Qwen broadphase follow-up audit is recorded in
`analysis/scene-broadphase-2bd528.md` (final read-only matrix, 2026-12-31).
The local listing now proves the `002BD6B4` base reload via its delay slot;
`002B1CE0` and `001A2720` listings also settle the child-address and fourth
halfword retry control. The walk-tail policy is instruction-level proven, but
live repeat-node and retained-one-on-zero cases remain uncaptured.
The current `analysis/pcsx2_scene.py` has dedicated `--traversal-exit`
filters. `repeat` selects either equality at `002ACE8C`, before the branch;
`retained` selects a zero candidate with the retained word set at `002ACE90`.
Both request a second stop at `002ACEB8`. The recorder saves the next pause,
so review both numbered debugger and register images against the two JSON
snapshots. Matching ticks and stack words alone cannot identify the stop PCs
or prove that the two stops belong to a single invocation.

The new `--traversal-exit open` starts directly at `002ACE94` for a current
repeat, `002ACEA4` for a previous repeat, or `002ACE90` for a retained one
on zero. `--traversal-control-after` permits a distinct retained-zero control
after a specified tick. `tools/check_traversal_exit.py --branch` compares
both reviewed register panes, stack slots and five global counters before
replay. Register transcription remains manual.

`scene-ddb94y82` ran the retained filter from tick 3400 through 16564
without a qualifying stop. `scene-hdapc62f` reached the zero control at
9400 with SP `01F7F380`; the original windows missed its saved return word.
It is excluded from paired replay. New captures scan a bounded 4 KiB stack
region in eight reads and keep candidate frame slots for register review.
`scene-xwfdu0l7` reached a zero control at 6820 under manager `013E1550`
(five registered). Both panes confirmed `002ACE90 → 002ACEB8`, SP `01F7F4E0`,
RA `002ACE68`, previous and candidate zero, current `014D4828`, result zero.
The checked EE and Windows/emulated ARM64 decisions agreed. These runs
leave all three rare outcomes open.

`scene-vkdhcpa1` and `scene-eh7dhrq1` now pair `002ACBB4` with `002ACC44`
at ticks 3464 and 4800. The entry points and directions match exactly, with
selected leaves `0116D500` and `0116A2C8`. All three outside starts from
`scene-2v0qr7ex` also match their retained point and direction words.
Manager selector/predicate/post ordering passed offline fixtures.
The `005071C8` tick-63341 slot mapping is recorded in the audit, but its raw
capture pane was not found among current `analysis/scene-*/paused.json`; this
does not establish general live array categories. The current synthetic runtime uses only record heads
`+0/+6` when mask bit `0x02` is set. Traversal charges each record visit
and each enumeration probe against one budget. Full policy alignment remains
open. This collision investigation ran separately from Android device tests.
The narrowest Phase 6 closure is offline instruction/fixture contract evidence;
it does not close end-to-end collision or authorize runtime category wiring.

## 2026-12-31 nested receiver and validation milestone

The serial integrated validator completed with exit 0 and
`analysis/phase6-nested-integrated.log` includes PASS coverage for 216 direct
capsule-side cases (108 hits), two live miss/hit pairs of the 0021A980 nested
receiver, and the 19-child 002B4800 loop. `scene-ins09h_k` tick 3802 confirmed
19 EE child misses, live first/last segments and bounded wrapper return.
`scene-jvad8xv6` tick 3599 confirmed child 3 won, both checked transformations,
atomic publication and the final 44 caller bytes. `scene-vagr4ft9` tick 3546
and `scene-euo54vu1` tick 3797 provided the two reviewed nonidentity miss pairs;
`scene-ofruupi1` tick 3800 confirmed nested dispatch. These remain host/EE
fixture evidence, not gameplay damage or effect confirmation.

The separate headless validator completed exit 0 as a partial run:
`analysis/phase6-nested-headless.log` reports 5 checks run and 0 failures.
That earlier run skipped CMake/CTest and Android NDK/device checks because
the tools and device were unavailable at the time. It does not
extend the PS2 parity claim. The live pair-consumer capture
`analysis/scene-q25z68gh` reached both `0031A814` and `0031A898` in private
muted card-disabled Chapter 1 mode. `tools/check_pair_consumer.py` replays the
EE instructions from the captured initial state and checks the final state.
`validate_phase6.ps1` runs this check; this establishes only the
consumer tail, not gameplay damage/effect semantics. Repeat/retained-one branches,
populated `+40/+50` categories, live nonidentity coverage beyond existing
fixtures, impact/effect behavior and runtime integration remain open.

The serial runner now checks 17 holder dispatch cases (body methods stubbed),
seven one-shot clock override cases with six flag-consumption rechecks, and
six array-motion query return gates with downstream services stubbed.
These establish internal ordering and argument flow. The outer holder caller,
holder update frequency, damage, effects and other gameplay consequences remain open.
In `manual-tvyihc1q`, all 1,393 holder examples under manager `00DCB8B0`
had table `00507198`, slot `+0C = 002B7030` and a null body. These samples
span six distinct holder addresses and ten record addresses. They establish
manager membership only. There are no call-site or per-hit timing traces in
this recording.
`scene-6rf8x5yv` used the dedicated `--holder-entries 6` mode after tick
3300. The regular record log includes 46 holder examples in that interval.
No `002B7030` stop was captured through tick 8689. This gives no caller
or cadence evidence. If a stop occurs, the recorder saves the checked
pool/key mapping alongside the numbered register panes for matching `a0`.

The ten-minute Chapter 3 reload session `manual-tvyihc1q` used
`--descriptor-heads`. `py -3 -B tools/check_descriptor_alignment.py analysis/manual-tvyihc1q`
matched all 8,749 stable snapshots to scene rows by manager and counter
across 8,379 distinct pairs, with no excess duplicates. The other 740 scene
rows have no corresponding snapshot. These rows provide no category evidence.
`check_descriptor_heads.py --require-observed` counted 36,568 mapped groups
(456 under `013E18C0`, 36,112 under `00DCB8B0`). Heads `00` and `08` were
populated 8,638 and 20,386 times. Heads `02` (`+40`), `04` (`+50`) and `06`
were empty at every sampled group. This cannot exclude transient populations
or establish repeat-node or retained-one-on-zero exits. Those require paired
debugger observations within a single traversal.

The capture validator accepted 9,489 samples, 9,186 successful manager walks
and 9,001 pool checks. The median interval was 63 ms; 8,323 integer counter
values were unsampled. Global face accepts increased by 63,412 over comparable
intervals. Replaying all 9,489 sampled masks (19 distinct) through the synthetic
API matched 303,648 frame-stat bytes on Windows and emulated ARM64. The record
audit matched all 409 change-log entries and observed different indices for
keys 571, 573, 574 and 575 across gaps. The serial Phase 6 runner keeps the
three older recordings mandatory and checks this fourth one when present.

`analysis/phase6-chapter3-integrated.log` records a successful serial run
with all four captures (28,492 sampled masks, 911,744 matching frame-stat
bytes) and 40 passing Python tests. The extracted optional capture function
also passed a separate Chapter 3 rerun and the isolated PowerShell tests.
`analysis/phase6-chapter3-headless.log` records six passes, zero failures
and one skip: host Clang was unavailable for the CMake/CTest host build.
Zig host checks and the NDK r30 ARM64 cross-build passed. No device ran
these builds.

`analysis/phase6-zig-headless.log` supersedes the earlier host build skip:
all seven ISO-free checks passed, including three Windows CTest cases
using Zig 0.14.1 and the NDK's Make and LLVM archive tools. The public ABI
fixture now checks oversized vector counts and invalid query handles.
The POSIX 16 MiB boundary fixture was cross-compiled for Android ARM64 and
Linux x86-64; the new boundary cases have not run on a POSIX host or phone.

The latest `analysis/phase6-controls-integrated.log` records a serial pass
for both new controls, the four manual recordings and 48 Python tests.
The later-window `--nested-hit` attempt `scene-xjjxol_e` reached tick 11334
without a qualifying stop after tick 4310. It supplies no additional hit
pair. The public diagnostic path retains the collision proxy and disabled impact callback.

The user-reported Chapter 3 restart (`manual-w7tvoj7n`, ten minutes)
yielded 9,509 samples, 9,137 valid regular walks and 8,980 pool checks.
All 304,288 bytes of frame statistics matched across Windows and emulated
ARM64 when replaying the sampled masks. At counter 61986 the pad changed
from 64 to zero between samples. Global face acceptance increased by
80,811 across comparable intervals; individual shots and damage cannot be
identified. That earlier recording sampled only the first descriptor head.

At manager `00DCB8B0`, base `00DCE3E0`, key 571 was observed at index 178
(counters 47376–55105) and later 0 (63081–63783); key 573 appeared at 180
(47263–54554) and later 1 (61988–63783). These ranges bound observations
in the change log. They do not establish continuous membership, identity
across reloads or which allocation operation occurred between observations.

The Phase 6B record-link safety fix now validates record indices, chain
back-links, destination heads, key arrays and list storage before mutation.
The preflight permits only the explicitly supported detached-record state
produced by `take_record()`; malformed links are rejected atomically. The
new `rdr_grid_safety` regression covers both the corruption case and valid
movement. On 2026-12-31, all four ISO-free CTest targets passed, along with
48 Python tests, 16 Android-validator tests, 14 diagnostic-launcher tests and
the optional-capture checks. No APK or device run was performed for this
source-only change.

The **Verified Foundation is complete (100%)** as of this checkpoint:
`tools/validate_phase6.ps1` completed successfully after the grid fixture was
updated to declare its bounded record capacity and neighboring links. The
final run passed loader/archive checks, native ARM64 and host checks, 90
static-call checks, 12 grid cases, lifecycle/owner/pose/vector suites,
geometry and scene-query replays, three private capture replays, ABI checks,
record-remap audits, and 48 Python tests. This 100% label covers the verified
foundation only; the five waived live collision branches and unsupported
impact/damage/effect behavior remain outside its boundary.

## Phase 5 — headless platform separation

`PORT_PLAN.md` item 5: controller packet sizing now has one core implementation,
and the Android wrapper obtains button history from runtime state. Synthetic
dispatch data is private to the fixture. The public ABI parity check matched
Windows and emulated AArch64 across 64 frames, 48 malformed packets and
miss/error/hit queries. Host smoke exercised two interleaved runtime handles.
The emulated ARM fixture uses a test allocator. The separate S22 run uses Android libc.

## Source

- Local ISO: `Red Dead Revolver (USA).iso`
- Boot executable: `SLUS_205.00`
- The ISO is intentionally not duplicated by this checkpoint.

## Findings

- Valid ISO9660 PS2 image.
- Executable is a 32-bit little-endian MIPS ELF (`e_machine = 8`).
- Entry point: `0x00800008`.
- One loadable segment at virtual address `0x00800000`.
- The visible `.text` is a small startup/loader stub.
- A custom loader/decoder appears to process data embedded after the stub.
- The stub transfers to `0x00100008` inside the recovered image. This is
  runtime startup. The call at `0x001001E4` targets probable `main` at `0x00199218`.
- PS2 platform targets to account for are EE, VU0/VU1, GS, SPU, DMA, I/O,
  controller, timing, and memory-card services.

## Generated files

- `tools/inspect_ps2_iso.ps1`
- `tools/decode_mips_stub.ps1`
- `analysis/SLUS_205.00`
- `analysis/elf-header.json`
- `analysis/program-headers.json`
- `analysis/sections.json`
- `analysis/startup-mips.txt`
- `tools/MipsLoaderEmulator/Program.cs`, `tools/validate_stage2.ps1`
- `analysis/stage2.bin` (raw, base `0x00100000`, length 4,497,384)
- `analysis/stage2-entry.txt`, `analysis/stage2-init.txt`, `analysis/stage2-main-candidate.txt`
- `GAME_LOOP.md`, `tools/trace_game_loop.ps1` and local listings under `analysis/`
- `UPDATE_PATH.md` (controller records, timing, dispatch and exit-bank limitations)
- `NATIVE_UPDATE.md`, `native/update.c`, `native/grid.c`, `native/update.h`
- `tools/validate_grid.ps1` (run through `validate_native.ps1`)
- `native/lifecycle.c`, `tools/validate_records.ps1`, `tools/check_records.py`, `tools/record_test.c`
- `native/grid_internal.h`, `tools/validate_placement.ps1`, `analysis/record-owner-*.txt`
- `analysis/holder-scheduler-audit.txt`, `analysis/pcsx2_manual.py`, `analysis/pcsx2_scene.py`
- `analysis/scene-candidate-2aca90-contract.md`
- `analysis/geometry-symbols.vers`
- `tools/validate_native.ps1`, `tools/validate_derived.ps1`, `tools/update_test.c`, `analysis/update-arm64.o`
- `PORT_PLAN.md`
- `QWEN_REVIEW.md`
- `LOADER_ANALYSIS.md`
- `CMakeLists.txt`, `native/android_api.c`, `native/android_api.h`, `tests/native_api_smoke.c`
- `ANDROID_RUNTIME.md`, `tools/validate_host_smoke.ps1`, `tools/validate_android_arm64.ps1`, `tools/validate_android_api.ps1`

## Resume commands

From `C:\Users\Zach\Documents\Random`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\inspect_ps2_iso.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\decode_mips_stub.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_stage2.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\trace_game_loop.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_native.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_runtime.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_host_smoke.ps1 -Zig C:\path\to\zig.exe
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_android_arm64.ps1 -Ndk C:\path\to\android-ndk
py -3 -B analysis/test_pcsx2_scene.py -v
py -3 -B analysis/check_pcsx2_scene.py analysis/manual-c5uh9w9f analysis/scene-8hv8j2p5
```

With `analysis/stage2.bin` present, `validate_native.ps1` runs the loop and pad
tests too. It uses Zig 0.14.1 from the OpenCode temporary directory. If that
cache has been cleared, supply `-Zig C:\path\to\zig.exe`. The host executes
the C tests. The script builds `analysis/update-arm64.o` and links
`analysis/libupdate-check.so` with undefined symbols rejected. It checks
both ELF headers. Android execution remains unverified.

## Latest verified milestone

`geometry_indexed_face` now covers `001A2720` triangle selection, the
conditional ABC to ACD retry and local result calculation. Windows and
emulated ARM64 matched 14 isolated MIPS cases with `0014D6E0` scripted.
Five invalid cases failed closed and an unused fourth index was ignored.
`native/vector.c` now recovers `0014D6E0` and the `0014D8C0` two-triangle
sibling as separate bounded APIs. `tools/validate_vector.ps1` passes 1,500
EE-reference cases on Windows and emulated ARM64. The `001A2720` listing proves
face `+10/+12/+14` map to B/E/F and `+16` supplies G for the B/F/G retry;
an asymmetric end-to-end fixture exercises the connected vector adapter.
The `002ACA90` note now records the proven root bounds, child address rule,
face address formation and slab-guided traversal boundary. At the `001A2720`
call site, the face index forms the face address; inside that helper `s2` is
the local-segment pointer. Runtime wiring remains open. `geometry_segment_box`
covers the generic slab calculation. Initializer `002B2178` and all 18 words
at `0074F428` in `scene-twsng4ji` establish the six axis directions.
The slab helper's reciprocal-then-multiply
arithmetic matches the local `002B1760` sequence. `tools/check_segment_box.py`
differentially executes the local words against the helper for 161 cases
(68 entries). `geometry_outside_entry` exposes the entering-plane direction
separately without claiming the unresolved scratch block. Targeted local-ISO stops at `002B1D88` and `002ACE8C` now confirm
the delta/reciprocal/current-point argument blocks and one nonzero child-pointer
return. The static caller listing resolves the branch policy: some paths force
the candidate to zero, current/previous-node repeats return zero, a zero
candidate otherwise returns the retained result flag, and other nonzero
candidates loop. `scene-j01_kg3j` and `scene-f9m53dcf` now confirm zero
walker and endpoint shortcut exits respectively, both with retained zero.
`scene-oidawej3` confirms an accepted leaf/point returned one. Repeat and
retained-one-on-zero outcomes remain synthetic. The traversal helper
remains outside runtime collision. `tools/validate_geometry.ps1`
compares the test-only C `probe_traversal` against 750 synthetic MIPS cases
on Windows and emulated ARM64 (502 selected leaves, 248 outside). The
10 joined iterations also match Windows and emulated ARM64 with budget
checks; 12 isolated caller fixtures are MIPS-only. Both saved
traversal stack windows are checked separately. A new paired capture,
`analysis/scene-__ek4dfd`, matched live `v0=011BDF8C` at tick 6000 against
offline EE, Windows and emulated ARM64 using six captured rows. The caller
continuation is predicted from the return stop; no final collision is inferred.
The `002ACA90` leaf scan is now exposed separately as checked
`geometry_leaf_entries`: node `+1C` points to a table with six bounds, count
`+18`, and packed indices `+1A+2*i`. It is fixture-tested on Windows and
emulated ARM64, with explicit host caps, and remains disconnected from
runtime collision. The accepted-face capture `analysis/scene-lnmoaziq` now
confirms one runtime table: count 6, indices 2189 through 2194, and decoded
bounds. Dedicated fixtures cover caller-capacity rejection, the internal
4096-entry cap, atomic output on a mid-list read failure, and overlapping output
span rejection. The endpoint gate now matches 652 local MIPS fixtures,
including disjoint slab intervals that still permit scanning. Runtime
empty/miss/fallback cases remain uncaptured.

`00472A70`/`004729D8` publication now copies point, vector, fraction, scalar
and status fields before writing the published object word last. The scene
fixture verifies the output words and partial-store failure behavior.

The `002BD528` listing has been mapped independently of the triangle work.
It has four mask categories: record heads `+0/+6`, manager arrays `+44`,
`+54` and `+20`, predicate slot `+108`, and category post-filter slots
`+A8/+AC/+B0/+B4`. Phase 6 verified the `+11C` descriptor remap, all
327,675 aligned source index cases and 99 synthetic EE loop cases. A live
sample confirmed six slots and a nonidentity mapping. The loop fixture stubs
two geometry calls. Separately, `probe_candidate` combines `transform_point`
with the recovered closed segment/sphere test. It passed 527 bounded integer
cases, 64 EE mask cases and 17 gate/error cases. Live predicate acceptance
and rejection matched. The `+20` host stage now dispatches `+B4`. All four
live output capacities matched the 128-index constructor default.
`scene-5up5fbkk` replayed 17 sources through the test-only predicate and
host walk on Windows and emulated ARM64. Only the `+1C` list was populated:
154,155,164; total 3 and flag 1 matched. Sixteen EE consumer cases and seven
atomic failure checks passed. The joined fixture checks source pool bounds
and evaluates predicates while walking. `scene-ow37233x` (return only)
reproduced `+30=[183]` and six `+1C` entries. `scene-abwt5i__` paired both
endpoints, five mapped rows, 35 sources and four accepted indices on Windows
and emulated ARM64. All 82 selectable rows lacked `+44/+54` heads at that
stop. Seek populated `+40/+50` in another scene or manager state. The map
producer passed 260 EE differentials; list tests cover 75 groups and reject
76 atomically. The synthetic runtime walk remains unchanged. See
`analysis/scene-broadphase-2bd528.md`.

The Z.ai capture evidence is now available through
`scripts/check_scene_captures.py`; the Windows wrapper
`tools/validate_scene_broadphase.ps1` also reruns the existing broadphase
loop/index checks. `geometry_box_contains` and `geometry_next_child` were
added as host-only boundaries with the unresolved child selector left as an
explicit hook. The synthetic runtime now uses the checked record-head portion
of `geometry_broadphase`; the exported broadphase C fixture remains archived
because its callback ABI and leaf-table capacity behavior target an older
native baseline. Array categories and mesh traversal remain disconnected.

The independent owner-pose helper is now bounded: `00147730`/`001477C8`
accept four XYZ groups, transpose the first three basis groups and compute
`-R^T*t` for the fourth. `native/pose.c` and `tools/validate_pose.ps1` cover
aliasing, malformed floats and ARM64 compilation. `owner_pose_compose`
matches 1,000 in-place integer products from the `00144850` interpreter.
Activation still accepts a host-supplied pose.

## Placement and owner milestone

`place_record`, `setup_record_owner` and `restore_owner_record` preserve
the allocated record and its key. A valid key reaches group 1 with either
definition flag. Only the set flag rebinds the current holder. The object
predicate tests a nonzero marker or an unexpired unsigned timestamp.
Secondary parking is rejected because the isolated EE sequence leaves
stale primary membership on restoration.

The `0x380`-byte gameplay entry's `+8C` array now connects to the record
owner. `link_entry_owner` resolves a name and constructs the callback.
`activate_entry_owner` follows `00454318` through preparation, enable,
activation and two grid restorations. `activate_record_owner` also covers
the non-null block reset at `00191520`. `update_record_owner` publishes
the pose and handles the parentless queue path. `record_owner_motion`
reports the service selected by `owner+168` and stops before execution.
See `NATIVE_UPDATE.md` for bounds and host-supplied allocations and poses.
The combined link/activation/update test uses a synthetic call order.

The native suite checks 90 direct calls and compares 34 successful
placement/owner cases on Windows and emulated ARM64. The secondary parking
guard and 68 malformed cases rejected without writes. The offline scene
tests and both saved capture checks pass. Nine additional owner breakpoints
in the local CSV are disabled; the sole enabled stop remains `002B7030`.

## Earlier record milestones

`release_record` and `register_holder` cover bounded tag 1/5 recycling and
external holder registration. Windows and emulated ARM64 matched 14 isolated
EE cases, including five re-registrations and two immediate record takes.
The empty pool and 39 invalid inputs are checked separately.

`update_holder_entry` now follows one real caller from `0046E9F8` through
the branch to `0046EBA4`. A definition flag selects a pose-only update or a
manager `+34` release followed by bodyless binding and `+20` registration.
Seven replacements and one pose-only update matched the EE with only the
fresh allocation supplied within the iteration. Thirty malformed inputs
and two original infinite-loop cases failed closed. See `NATIVE_UPDATE.md`
for storage, lookup and commit restrictions. The 640-frame synthetic replay
still matches all 48,912 output bytes on emulated ARM64.

This sequence can produce the observed group 33 to 43 change at index 181
in `manual-c5uh9w9f`. Its execution in that session remains unverified.
The next targeted isolated stops are `0046EB1C/2C/78/84` for replacement
and `002B7030` for scheduling. The read-only manual sampler can now record
regular keys, two pool heads, object state and possible owner links. These
new fields have offline tests only. No new gameplay session was started.

## Scene-query milestone

`scene_query` now separates candidate enumeration, object-frame conversion,
nearest acceptance, publication and the final published-word result. The
runtime enumerates manager list membership with bounded links rather than
scanning free/parked records, reloads the output limit for each candidate and
validates the declared record count and record/head bases before walking, and
fails closed on malformed guest paths. Its narrow phase remains the validated
sphere proxy, with unresolved services represented by explicit host hooks.

The manager reset offsets are `+4E/+3E/+2C/+18` (hex). The synthetic
walk skips groups 0 and 1 and rejects duplicate links. The runtime suite
includes 27 host checks and 61 MIPS comparisons on both Windows and
emulated ARM64, using identical starting memory and scripted services.

`validate_native.ps1`, `validate_runtime.ps1` and
`py -3 -B analysis/test_pcsx2_scene.py -v` pass after integration. The replay
still matches all 48,912 bytes on emulated ARM64. This milestone does not claim
exact triangle collision or impact/effect semantics.

## Next milestone

The outer loop
at `0x001005C8` calls `0x001018A0` until byte `0x004F7C7D` becomes nonzero.
See `GAME_LOOP.md` and `UPDATE_PATH.md`. The installed table resolves
`0x00236A04` to `0x00236A38`. See `NATIVE_UPDATE.md` for the callback
walk and probable UI path. `0x004C50EC` resolves to `0x002B2F48` for the
observed initializer. The record walker now has a tested spatial grid path
and a transform snapshot callback. The separate holder method forwards the
delta to `0x003EDD08`. Slot `+0x24` (`0x003EDE40`) now runs both integration
branches, including rotation. `0x00283E28` now computes the packed transform.
The host matched 12 grid, one direct transform and 19 timed body fixtures.
Periodic maintenance `0x003ED778` and the alternative solver `0x003EE3E0`
now execute on both sides, including the seed update and singular systems.
`step_derived_pre_service` now matches one inactive and sixteen derived
linear/angular count fixtures through the first unresolved service boundary.
The scheduler investigation distinguishes the holder method `002B7030` from
the larger per-entry gameplay update `004566D8`, called by `00458AC8` in a
`0x380`-byte entry loop. The explicit native holder loop remains unchanged
until the original dynamic caller and membership are recovered. The
`0046E940` construction path binds a holder and calls manager slot `+20`
(`002B3110` -> `002BB738`) to allocate/link a manager-owned `0x2C0` record;
the separate `0046D650` path can rebind the existing holder and calls
manager slot `+40` (`002B3150`) for group-one placement. Neither decoded path proves child-tree membership
or frame scheduling, and no direct `jal 002B7030` was found.
The factory at `002516B8` selects type-3 constructor `0024FE68` or type-4
constructor `002505F0`; their installed tables (`00505EE0` and `00505E98`)
and the base table (`00505F70`) all resolve slot `+0C` to `0024EF40` at the
`00458AA8` entry-object dispatch. This is a common gameplay-entry callback,
not the holder `002B7030` scheduler.
The `004589F8` entry loop bypasses the callback and all four following
calls when the auxiliary pointer is present, its `+0x0C` child is missing
or has byte `+0x264` clear, and the float at `*(aux+0x18)+0x10` fails
the `<= 0` test. Otherwise the known tables call `0024EF40`, then run
`004579C0` conditionally, followed by `004566D8`, `004575C8` and
`00458688`. This is entry-object frame-order evidence, not holder
activation/scheduling evidence.
The four derived helper services now have checked APIs and MIPS/native
fixtures. The rotation fixture was corrected to pass a single-precision
delta rather than an integer zero.
The former empty movement query is now the bounded scene-query pipeline above,
using the proven transformed center and radius as a narrow-phase proxy. It
fails closed for unknown geometry/effects and has a dedicated hit/miss fixture.
Next recover the pose operations `00147730`/`00144850`, motion services
`00191008`/`00190A28`, and callback `0046DA00`. Check the live registry
`+48` dispatch and timing of owner activation, pose publication and grid
walking independently of the holder scheduler. Keep the synthetic schedule.
Automated PCSX2 runs reached Chapter 1; see `analysis/pcsx2-chapter1.md`.
Direct breakpoints at holder `002B7030`, body slot `002B7234`, and body
slot `002B7274` produced no secondary stop through the documented Chapter 1
input runs. This is negative evidence for the observed holder population,
not a global scheduler result.
The player reported reaching Chapter 2 in the manual session. Capture
`manual-c5uh9w9f` shows a manager change and three embedded bodies in one
sample. The chapter boundary was not timestamped. See
`analysis/holder-scheduler-audit.txt` for the observed layout and next
breakpoint targets. No execution of the holder scheduler was verified.
Only the startup zero-fill has been observed writing the watched exit
selector; later producers remain unresolved. Native startup remains open.
Keep analysis local; graphics and full Android application packaging remain
deferred. The headless C ABI/NDK build foundation is documented in
`ANDROID_RUNTIME.md`; the S22 results above cover the diagnostic runtime only.

## Qwen status

Qwen reconnaissance completed once. Its verified findings are recorded in
`QWEN_REVIEW.md`. A follow-up verification pass was stopped on request; no
unsaved result from that pass should be considered part of the project.

## Derived-body service trace validation, 2026-12-31

The derived-body service trace validation is complete. `tools/validate_derived.ps1`
verified 90 static calls and tested the isolated loop with simulated subsystem calls:
- PASS initial=1 samples=[] ticks=0 shutdown=1
- PASS initial=0 samples=[1] ticks=1 shutdown=1
- PASS initial=0 samples=[0,0,1] ticks=3 shutdown=1
- PASS pad mode 00 copied=0 mask=0000
- PASS pad mode 41 copied=4 mask=0140
- PASS pad mode 73 copied=8 mask=0140
- PASS pad mode 79 copied=20 mask=0140
- PASS context table 00505430 slot +10 -> 00236A38; input types 0 and 6 distinct
- PASS both clock conversions use approximately 1/294912000 seconds per tick
- PASS 9 complete loop intervals: two VBlanks and one submission each
- PASS 164 unpaused clock intervals, 328 fields, 164 submissions; mean 33.3572 ms, 29.979 Hz (EE time)
- Saved 13 candidate address calculations/stores for bank review
- **PASS 1 inactive and 16 derived linear/angular count fixtures; body state and first service match**

All derived-body service trace validation tests passed, confirming ABI parity and service boundary tracing evidence.
