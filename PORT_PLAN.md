# Red Dead Revolver ARM64 port

This workspace contains analysis of a legally owned local PS2 dump. It does
not include redistributed game data.

## Initial reconnaissance

- Disc image: `Red Dead Revolver (USA).iso`
- Boot executable: `SLUS_205.00`
- PS2 ELF: 32-bit little-endian MIPS (`e_machine = 8`)
- Entry point: `0x00800008`
- One loadable segment:
  - file offset `0x1000`
  - virtual address `0x00800000`
  - file/memory size `1,823,667` bytes
- Sections:
  - `.text`: `0x00800000`, 1,496 bytes
  - `.rodata`: `0x00800600`, 1,822,131 bytes
  - `.reginfo`, `.sbss`

The very small `.text` section and the jump from the startup stub to
`0x00100008` suggest that the executable contains a loader/relocation stub and
that substantial runtime code may be loaded or unpacked from disc data. This
must be confirmed before treating the ELF as the complete game code.

## Port strategy

1. Build a deterministic ISO reader and extract only small metadata plus the
   executable into `analysis/`.
2. Obtain a MIPS disassembler capable of PS2 R5900 instructions and generate
   an address-labeled listing of the startup stub.
3. Trace the boot path: disc reads, decompression/relocation, module loading,
   initialization, and the first game loop.
4. Define an ARM64 platform boundary:
   - `PlatformFile` / ISO data access
   - `PlatformMemory` and DMA-like transfer queues
   - `PlatformThread` / synchronization
   - graphics command translation to Vulkan
   - audio mixer/output
   - controller, save, timing, and vibration services
5. Keep game logic/data behavior separate from the replacement platform layer.
6. Validate each subsystem against the original PS2 behavior before attempting
   Android packaging.

## Phase 0 — bounded EE execution boundary

The host now has a caller-owned 32 MiB RDRAM/16 KiB scratchpad map, a bounded
partial MIPS/R5900 interpreter, and startup adapters for syscalls 60/61. ISO-free
CTest fixtures cover the synthetic instruction/service cases. An opt-in private
ISO integration executes actual stage-2 code for 1,076,083 instructions, invokes
both startup adapters, then stops at unsupported syscall 64 at `0x003CB224`.
The syscall ABI is grounded in PS2SDK declarations/startup assembly and the EE
syscall reference, but exact BIOS handler side effects have not been compared
against reference execution. Full EE/GS/VIF/DMA services and complete stage-2
execution remain open; details and hard limits are in [`EE_RUNTIME.md`](EE_RUNTIME.md).
This is a validated partial execution path, not an end-to-end boot claim.

## Phase 5 — platform separation

Item 5 is complete for the current headless slice. `android_api.c` owns host
allocation, handle registration and ABI checks. Its private synthetic fixture
supplies dispatch words. Core code owns packet interpretation, guest offsets,
frame scheduling and query behavior; it has no dependency on the Android API
or synthetic seed header. Future services must preserve this dependency direction.

Regression checks: `tools/validate_api_parity.ps1`, `tools/validate_native.ps1`
and `tools/validate_runtime.ps1` (run serially). See `ANDROID_RUNTIME.md`
for the emulation boundary. Full platform services and verified runtime
traversal remain open. The Android device results below cover the synthetic core.

## Phase 6 — subsystem validation

**Full end-to-end Phase 6 remains open.** The private boot and scene paths
now execute in C. Full acceptance still requires the recovered startup
sequence to reach the original frame loop, the correct owner schedule and
collision side effects, and matched platform behavior on Android. The
headless suite and offline APK checks cover only their stated boundaries.

The host can now read the private disc through `Disc`, reproduce the entire
stage-2 image and prepare the `SetupThread` request at `00100184`. A bounded EE
execution slice and caller-owned RAM/scratchpad map exercise the startup
service ABI in synthetic tests and in the diagnostic APK. Both host and
Android execute the actual stage-2 entry through syscalls 60/61, then stop
fail-closed at unsupported syscall 64 at `0x003CB224` after 1,076,083
instructions on the current image. This is not a reference BIOS result and
has not executed the complete stage-2 image or reached a playable startup.
The diagnostic frame uses the recovered dispatch words separately. The Android
path borrows the selected descriptor and copies only into its bounded
caller-owned EE RAM.

### Android bounded EE boundary — 2027-01-02

The diagnostic APK offers an explicitly selected, read-only local-image trace.
It uses Android's document picker, `PosixDisc`, the real native loader and the
bounded EE core to execute the recovered stage-2 path through syscalls 60/61.
On the connected SM-S901B, the real 2.34-GB image reached unsupported syscall
64 at `0x003CB224` after 1,076,083 instructions, matching the host boundary.
The host now has
a bounded partial MIPS/R5900 interpreter (`native/ee_cpu.c`), a caller-owned
32 MiB RDRAM plus 16 KiB scratchpad map (`native/ee_memory.c`), and bounded
startup adapters for syscalls 60/61. Synthetic tests cover these boundaries;
they do not demonstrate PCSX2/BIOS parity or a game boot. See `EE_RUNTIME.md`.
Full R5900/MMI/VU execution, exceptions/interrupts, precise timing, GS/VIF/DMA
and other platform services remain open. Verify each later service/module
dependency as control flow reaches it. Do not substitute an Android `pthread`,
fabricated service success, synthetic loop, or diagnostic frame. Guest code is
MIPS, not ARM64.

The ISO-free suite passed (7/7 checks; latest Windows CTest rerun 9/9), as did the local NDK
ARM64 cross-build, serial Phase 6 validation (98 Python tests), Android
validator offline tests (16/16), launcher offline tests (14/14), APK
signing/alignment, and the Android packaged JNI checks. The connected SM-S901B
installed the updated APK and executed a real
2.34-GB ISO through the bounded EE path. It matched the host boundary at
1,076,083 instructions and syscall 64 at `0x003CB224`; the captured log is
`analysis/diagnostics/device-ee-stage2.log`. No game-loop iteration is proven.
The focused host and emulated-ARM64 tests validate the request boundary and
reject any changed word; they do not claim BIOS parity.
The clean device repeat in
`analysis/diagnostics/device-ee-stage2-repeat.log` matches the first run after
timestamp and process-ID normalization.
The formal launcher validator and NDK-backed device checks additionally pass
for the static public-ABI smoke, contract, and shared-library smoke paths.

Run `powershell -NoProfile -ExecutionPolicy Bypass -File tools/validate_phase6.ps1`
from this workspace. It regenerates the local stage-2 image twice, checks ISO
and archive reads, runs the native and runtime suites, replays three required
private manual recordings through the public ABI, and runs offline validator tests.
Keep this serial because the suites regenerate shared listings. It requires
the local disc, recovered executable, debugger captures and build tools.
`validate_headless.ps1` remains the separate ISO-free smoke check.

The serial runner also checks `analysis/manual-tvyihc1q` when present. Only
an absent directory skips the Chapter 3 checks. The runner requires nonempty
scene, record and descriptor files, validates the sampling intervals and key
remaps, audits mapped heads and runs API parity. Each descriptor snapshot
consumes one matching `(manager, counter)` scene row. Partial coverage is
allowed; missing groups across the entire file fail the audit. Observed
groups with empty heads are valid. Run `tests/test_phase6_optional_capture.ps1`
for isolated runner checks using temporary files and mock commands.

The comparisons have different scopes. Loader and archive checks use local
reference bytes. Recovered routines use bounded EE traces, with select PCSX2
captures for live inputs and outputs. Runtime and API replay compare Windows
with emulated ARM64; matching those targets alone cannot establish PS2 parity.
`Runtime.scene` binds a stable read-only scene for direct and scheduled
queries. A null binding keeps the public diagnostic sphere proxy. The private
runtime accepts explicit holder schedules and optional host impact services
for bound scenes. `validate_geometry.ps1` includes the live
selected-face, duplicate, three paired clipped starts and complete six-candidate
query replays, two synthetic transformed mesh queries, 1,000 in-place pose
comparisons and 1,000 owner-chain comparisons. The aggregate also audits
sampling gaps and record-key remaps in each included recording. It checks
holder dispatch, clock override and array-motion return gates. The ISO-free
scheduled test runs on Windows and emulated ARM64. It exercises the clock
override, motion filters, shared budget, the stop on an unbound hit and one
successful deactivation and point dispatch with a supplied effect handler.

The live constructor replay matched three complete bodies at tick 3128 on
Windows and emulated ARM64. For live integration, capture each timed call's
entry and return, including the body address, counter and entry `f12` bits.
`tools/check_body_state.py` compares each call independently. An ordered
holder trace is still required to establish which bodies run each frame.

The 2027-01-01 serial run (`analysis/phase6-physics-integrated.log`) passed the
loader, asset, native, runtime and geometry suites, four manual API recordings
and 62 Python tests, including the new body replay tests. The four recordings
cover 28,492 sampled masks and 911,744 matching frame-stat bytes. The latest
ISO-free run passed 7/7 checks. The January 2 Windows CTest rerun passed 9/9.
The earlier `analysis/phase6-scene-headless.log`
records 7/7 ISO-free checks, including 5/5 Windows CTests, the freestanding
ARM64 scheduled scene and the NDK cross-build. The signed APK passed offline
verification. The earlier milestones below describe previous builds.

As of 2026-12-31, `analysis/phase6-nested-integrated.log` confirms a serial
PASS for the local stage-2, native, runtime and geometry suites, 31 offline
validator tests, 216 capsule-side cases (108 hits), and the two 19-child nested
receiver replays. `scene-ins09h_k` proved all 19 misses and wrapper return;
`scene-jvad8xv6` proved child 3 of 19 won and checked publication plus all 44
result bytes. Both live local-coordinate pairs and atomic native replays passed.
`analysis/phase6-nested-headless.log` reports 5 running checks, 0 failures and
2 explicit skips: CMake/CTest and the Android NDK/device were unavailable then.

The subsequent `analysis/phase6-chapter3-integrated.log` covers four
recordings and 40 passing offline Python tests. The separate
`analysis/phase6-chapter3-headless.log` includes the NDK ARM64 cross-build:
six checks passed and only the host Clang CMake/CTest check was skipped.
This run did not use a phone.

The subsequent `analysis/phase6-zig-headless.log` records 7/7 checks passed
with no skips. See the extended Windows runner instructions in `README.md`
for the Zig host CMake fallback. The three Windows CTest cases and Android
cross-build cover the diagnostic API. Physical execution of the expanded
contract and the new POSIX boundary cases remains separate.

The current/previous repeat and retained-one exits and populated `+40/+50`
lists remain deferred. The bound runtime rejects these paths. Phase 3/4 closure
also remains open: no caller/cadence trace for `002B7030`, complete live
holder schedule, multi-frame moving-body parity, verified nonzero force producer or
physical collision response has been recovered. `analysis/phase3-phase4-closure-audit.md`
records proven, probable and unresolved findings; `tools/check_physics_trace.py`
validates paired frame-correlated captures without changing the synthetic
runtime default. Remaining work includes integrating a changing gameplay scene,
impact/effect semantics, frame/owner scheduling, input/timing, rendering, audio
and storage. The live
`--pair-consumer` capture `analysis/scene-q25z68gh` reached both `0031A814` and
`0031A898` in the private muted card-disabled Chapter 1 run. Its bounded
instruction comparison covers the inverted hit byte, channel total and
rate-limited update, and is included in `validate_phase6.ps1`; it does not establish
full downstream impact or gameplay damage semantics.

For traversal review use `analysis/pcsx2_scene.py`. The `repeat` filter
combines both repeat cases. Distinguish equality with the current node from
equality with the previous node by checking current first. Require the two
actual PCs, SP, RA, previous node, candidate, retained word, tick and final
result from the same invocation. The earlier accepted-point result of one
does not cover a retained one on zero. For holder scheduling, a separate
entry trace at `002B7030` must correlate the caller, holder argument, counter,
holder fields and record/key. Snapshot intervals cannot establish call cadence.

For controller-only observation use `tools/capture_physics.py --play` and
check the private run with `tools/check_physics_capture.py <folder>`.
Keep the independent `00456924` partial and `00456E20` final body calls
separate from holder scheduling. The serial Phase 6 runner now includes
`validate_partial_body.ps1 -Arm64` to check their synthetic timing and
108-word results. The separate menu control covers three outer intervals.
`physics-djsmsu7u` captured 35 bindings and 11 paired independent body
steps under a second manager. The producer and wrapper replay matched
zero-force stationary inputs. This run supplied the derived return.
The focused `physics-isx4h8q1` run then verified four independent derived
returns with native state carried forward. Each of two complete outer
intervals had one embedded step and no `002B7030` stop. The sampled
body remained stationary. Use `--play --watch` for longer controller
runs targeting holder replacement and array motion. This mode filters
the repeated embedded steps and cannot establish their cadence.

The optional `scene-xwfdu0l7` and `scene-lv5gax64` regressions cover a
zero candidate with retained zero and the `+20` source predicate respectively.
For targeted runs `--traversal-exit open` watches the three missing paths,
and `--source-control-after` watches the `+44/+54` source calls before
filtering. Keep fallback controls separate from the open cases. A dedicated
`--holder-entries` capture saves up to eight stops with key mappings when
available. Use only the isolated, muted, card-disabled profile.

## Android diagnostics

The signed diagnostic APK passed signature and 16-KiB alignment checks. On the
Galaxy S22 (SM-S901B, Android 16), packaged JNI runtime, contract, scheduled
scene, file and malformed-image checks passed twice via `app_process64`; the
formal launcher validator and NDK-backed device checks also passed. A real
2.34-GB ISO followed the bounded Android stage-2 path through syscalls 60/61
and stopped at unsupported syscall 64 at `0x003CB224`, matching the host after
1,076,083 instructions. Logs are
`analysis/diagnostics/device-ee-stage2.log` and
`analysis/diagnostics/device-ee-stage2-repeat.log`.
The APK remains diagnostic-only: no playable startup or game loop is proven.
Visual rerun, rotation and background/resume behavior remain separate device
validation gaps.

## Remaining work split

| Area | Lead | Evidence needed before integration |
| --- | --- | --- |
| Android launcher, lifecycle and device validation | Copilot | Verify installed-app rerun, rotation and background/resume visually. Preserve user data and require explicit installation; the bounded EE device run is not playable-startup evidence. |
| File access and loader | Main agent | Compare bounded file reads against host fixtures. Verify the loader's actual initialization sequence and service calls before connecting startup. Keep game data out of the APK and require explicit read-only selection. |
| Frame scheduling and collision | Main agent | Verify the live holder schedule and changing scene state. Preserve the fail-closed boundaries on deferred traversal and array paths. |
| Android input, timing, vibration and storage | Copilot | Test isolated adapters with generated inputs and disposable data. Keep real controls and saves untouched. |
| Rendering and audio | Copilot | Validate Android output paths with original synthetic fixtures. Integration depends on verified command and buffer formats from the main agent. |
| Gameplay, impacts, damage and effects | Main agent | Compare state changes against local reference observations; leave unsupported callbacks disabled. |

These are historical work assignments. The diagnostic APK has no game boot path.

## Recovery status

The local loader emulator recovered a 4,497,384-byte image. The partial EE
disassembler covers the startup path through a probable `main` call.
The C implementations cover child traversal, final clock clamping, registered
dispatch, indexed record traversal, queue insertion, spatial grid updates,
transform snapshots, packed point transforms, the timed body method and
body integration, including the alternative solver, periodic maintenance and
the derived-body constraint pre-service boundary. `CMakeLists.txt` now builds
the same C11 sources as an Android `arm64-v8a` shared library and host test
target; `native/android_api.h` exposes an ISO-free deterministic smoke boundary.
The host path, Android-target AArch64 object compile and NDK shared-library
device smoke test are validated. See `NATIVE_UPDATE.md`,
`ANDROID_RUNTIME.md` and `CHECKPOINT.md` for validation scope and the next
tracing targets.
