# Android ARM64 integration report

## Result

Added a headless, Android-facing foundation around the existing C11 verified
slices. This is not a claim that the complete PS2 game boots. The version-1
public C ABI is `native/android_api.h`:

- `rdr_runtime_create` — initializes an ISO-free deterministic synthetic scene.
- `rdr_runtime_step` — submits bounded pad bytes, finite float bit patterns and
  impulses, then advances one synthetic frame and publishes `RdrFrameStats`.
- `rdr_runtime_scene_query` — runs bounded scene query with `-1` error, `0` miss,
  `1` hit behavior.
- `rdr_runtime_shutdown` — frees runtime-owned memory and nulls the handle slot;
  a null handle slot can be shut down repeatedly.

The boundary checks handle registration, pointer nullness/alignment, declared
capacities and counts, pad size limits, finite IEEE-754 encodings and query
budgets. All API calls must be serialized. A C API cannot prove that a
non-null caller address is mapped, so callers must supply real storage matching
the declared capacities. Guest addresses remain checked 32-bit data; no guest
address is called as a host function pointer.

`CMakeLists.txt` defines `rdr_core`, `rdr_api`, `rdr_android`, `rdr_api_smoke`,
`rdr_api_shared_smoke`, and `rdr_api_contract`. Windows host validation is
`tools/validate_host_smoke.ps1`;
Android NDK cross-compilation is `tools/validate_android_arm64.ps1`. The
standalone `tools/validate_android_api.ps1` checks an Android-target AArch64
relocatable object when an NDK sysroot is unavailable.

## Build commands

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_host_smoke.ps1 -Zig C:\path\to\zig.exe
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_android_arm64.ps1 -Ndk C:\Android\Sdk\ndk\<version>
```

Set `ZIG`, `ANDROID_NDK_HOME`/`ANDROID_NDK_ROOT`, `CMAKE`,
`RDR_ANDROID_BUILD_DIR`, or `ANDROID_PLATFORM`, or pass `-Zig`, `-Ndk`,
`-CMake`, `-BuildDir`, `-Platform`, and `-Generator` as appropriate. The Android target uses
`arm64-v8a` and API 24 by default. On a clean Windows build with no explicit
`-Generator` or `CMAKE_GENERATOR`, the validator uses `MinGW Makefiles` with the
NDK's `prebuilt\windows-x86_64\bin\make.exe` when present; it does not choose
a generator over an explicit selection or a build directory that already has a
CMake cache. The validator checks the shared library, both smoke executables,
and `rdr_api_contract`. `-RunOnDevice` optionally runs the static smoke,
contract, and shared-library smoke binaries with adb. If CMake is unavailable,
the host script falls back to the same Zig/Clang-built public API smoke
executable and a host shared library.

## Tested architectures and limitations

- **Windows x86_64 host:** Zig 0.14.1 compiled a host shared DLL and ran the
  public API smoke fixture without ISO, emulator or network access. At the time
  of this original report CMake was unavailable, so the host CMake link target
  could not be executed; the later NDK build validation is recorded below.
- **Android-target AArch64:** Zig compiled the complete ABI/core to a
  little-endian ELF64 relocatable object. Existing validation also exercised
  freestanding Android ARM64 replay/query objects and matched the emulated
  ARM64 replay byte-for-byte.
- **Not tested at the time of this original report:** Android NDK CMake link,
  physical Android execution, JNI/Java packaging, or game startup. The subsequent
  NDK cross-build, physical device run and Java/JNI packaging checks are noted
  below. Game startup remains untested.

The synthetic runtime uses the established sphere proxy. Scene prepare/notify/
post/finish fixture hooks remain no-op synthetic host services; the impact
callback remains absent. Graphics, audio, storage, damage/effects and gameplay
semantics are not guessed. Runtime enumeration now uses the checked
record-head (`+0/+6`) broadphase stage through a synthetic adapter; the
manager-array stages and unresolved `002B1D88` traversal remain disconnected
and unverified. Full scope is in `ANDROID_RUNTIME.md`.

## Changed source/documentation files

- `CMakeLists.txt`
- `ANDROID_RUNTIME.md`
- `ANDROID_INTEGRATION_REPORT.md`
- `CHECKPOINT.md`
- `PORT_PLAN.md`
- `native/android_api.c`
- `native/android_api.h`
- `native/runtime.c`
- `native/runtime.h`
- `tests/native_api_smoke.c`
- `tools/validate_android_api.ps1`
- `tools/validate_android_arm64.ps1`
- `tools/validate_host_smoke.ps1`
- `tools/validate_lifecycle.ps1`

The new host validation emits ignored build outputs under `analysis/`, including
`rdr_api_smoke.exe`, `rdr_android_host.dll` and `rdr-api-arm64.o`.

## Exact validation output

### `tools/validate_host_smoke.ps1 -Zig ...`

```text
CMake not found; using the equivalent direct host compiler smoke path.
PASS public C ABI: init, 4 frames, controller changes, query hit/miss/error, malformed inputs, teardown
PASS Android-target AArch64 C ABI/core ELF64 object (relocatable; NDK shared-library link not performed)
PASS host C ABI smoke: initialization, frames, input, query hit/miss/error, malformed inputs, teardown
```

### `tools/validate_native.ps1`

```text
Verified 90 static calls. Testing isolated loop with simulated subsystem calls:
PASS initial=1 samples=[] ticks=0 shutdown=1
PASS initial=0 samples=[1] ticks=1 shutdown=1
PASS initial=0 samples=[0,0,1] ticks=3 shutdown=1
PASS pad mode 00 copied=0 mask=0000
PASS pad mode 41 copied=4 mask=0140
PASS pad mode 73 copied=8 mask=0140
PASS pad mode 79 copied=20 mask=0140
PASS context table 00505430 slot +10 -> 00236A38; input types 0 and 6 distinct
PASS both clock conversions use approximately 1/294912000 seconds per tick
Saved 13 candidate address calculations/stores for bank review
PASS Android ARM64 shared library linked with no undefined symbols
PASS Android ARM64 object; host C matched MIPS callback order and six clock cases (0.0001..0.1)
PASS registered callback, record traversal and queue counts 0, 199, 200
PASS 12 grid, 1 transform, 19 body, 4 lifecycle and 5 motion scheduler cases; synthetic memory matches
PASS Windows and emulated ARM64: 14 MIPS release cases including 2 immediate takes and 5 re-registrations; empty pool; 39 rejections without writes
PASS Windows and emulated ARM64: 7 MIPS holder replacements, pose-only branch, 2 EE loop guards and 30 malformed entries rejected without writes
PASS Windows and emulated ARM64: 34 MIPS placement/owner cases, secondary parking guard and 68 invalid cases without writes
PASS 1 inactive and 16 derived linear/angular count fixtures; body state and first service match
PASS four derived helper services; side effects match the MIPS probe
PASS local 002B1760 MIPS words versus geometry_segment_box: 135 cases, 42 clipped entries
PASS Windows and emulated ARM64: leaf-table bounds, packed indices, touching entry, non-leaf gate, empty, cap rejection, atomic read failure output-alias rejection and non-leaf short circuit
PASS Windows and emulated ARM64: 14 MIPS indexed faces, 5 rejections, unused fourth index and vector adapter
PASS Windows and emulated ARM64: 14 MIPS start cases, 11 MIPS face cases, 11 rejection cases
PASS Windows and emulated ARM64: segment/AABB slab entry, parallel miss, degenerate miss and malformed rejection
PASS Windows and emulated ARM64: broadphase category order, predicate short circuit, cycle budget and unknown-mask rejection
PASS 00147730/001477C8 pose inverse: transpose, -R^T*t, alias and rejection cases
PASS Android ARM64 pose object compiled without external dependencies
1500 vector cases; codes [((1, 0), 58), ((1, 1), 1), ((1, 2), 254), ((1, 5), 98), ((1, 9), 63), ((1, 10), 26), ((2, 0), 139), ((2, 3), 460), ((2, 5), 155), ((2, 6), 53), ((2, 7), 145), ((2, 8), 48)]; failures 0
```

### `tools/validate_runtime.ps1` (default, including ARM64 emulation)

```text
PASS freestanding AArch64 PIE, 16 KiB aligned, no loader or relocations
PASS Windows 640 frames, 3200 body updates, 1921 record visits, 2 moves
PASS deterministic replay, capacity, short input, invalid pad and invalid dispatch
PASS emulated ARM64 matched all 48912 output bytes including final arena
PASS query hit/miss, invalid target, free/parked exclusion, secondary chain, cycle and duplicate
PASS Android ARM64 scene query object linked with no undefined symbols
PASS valid hit: return 1, published point/vector/scalar/status and receiver
PASS valid miss: return 0, cleared word, limit stays 2.0, no publication
PASS nearest of three: limits 2.0, 0.8, 0.3; second candidate published; third rejected
PASS nearest first: later candidates still receive the narrowed limit
PASS candidate rejection: index 0 skipped, index 1 published
PASS list mask: list 0 is masked off, list 1 supplies the candidate
PASS invalid target: null output: no store
PASS invalid target: misaligned output: no store
PASS invalid target: null manager: no store
PASS invalid target: NaN endpoint: no store
PASS invalid target: missing hook: no store
PASS malformed: null parent: rejected before narrow phase
PASS malformed: null receiver: rejected before narrow phase
PASS malformed: NaN position: rejected before narrow phase
PASS malformed: fraction outside [0,1]: contract violation
PASS malformed: fraction above limit: second acceptance rejected
PASS cyclic candidates: 50 candidates, then budget exhaustion
PASS budget: exhausted at entry: no write
PASS budget: exhausted after publication: the published word is not reported as a hit
PASS publication: hook fails: no notification
PASS publication: partial write: partial output is discarded through the return value
PASS publication: bus store fails: scene_publish reports the failed result copy
PASS publication: rejects fraction 2.0: no store
PASS object frame: start (-1,1,1), end (-4,-2,3) for a 90 degree row basis and (10,20,30)
PASS object frame rounding: 0.5+0.25+0.125 = 0.875 exactly
PASS end snap: x snapped, y and z kept
PASS state clears: only manager +4E +3E +2C +18 cleared
PASS: 27 checks, 0 failures
PASS Windows and emulated ARM64: 61 scene queries matched 002BF168
```

### `tools/validate_services.ps1`

```text
Verified 90 static calls. Testing isolated loop with simulated subsystem calls:
PASS initial=1 samples=[] ticks=0 shutdown=1
PASS initial=0 samples=[1] ticks=1 shutdown=1
PASS initial=0 samples=[0,0,1] ticks=3 shutdown=1
PASS pad mode 00 copied=0 mask=0000
PASS pad mode 41 copied=4 mask=0140
PASS pad mode 73 copied=8 mask=0140
PASS pad mode 79 copied=20 mask=0140
PASS context table 00505430 slot +10 -> 00236A38; input types 0 and 6 distinct
PASS both clock conversions use approximately 1/294912000 seconds per tick
Saved 13 candidate address calculations/stores for bank review
PASS four derived helper services; side effects match the MIPS probe
```

### `tools/validate_lifecycle.ps1` and missing-NDK behavior

`validate_lifecycle.ps1` passed directly; it bootstraps its fixtures through
`validate_native.ps1` and emitted the exact `validate_native.ps1` output above,
including `PASS 12 grid, 1 transform, 19 body, 4 lifecycle and 5 motion scheduler
cases; synthetic memory matches`.

With no NDK configured, `tools/validate_android_arm64.ps1` exited nonzero with:

```text
Android NDK not found. Install the Android NDK and pass -Ndk C:\path\to\ndk or set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT).
```

## Current Windows NDK build validation

A clean Windows ARM64 cross-build with local Android NDK r30 and CMake 4.5.2
completed in `analysis/copilot-android-build`. The validator selected
`MinGW Makefiles` and the NDK's Windows `make.exe`; it produced `librdr_android.so`,
`rdr_api_smoke`, `rdr_api_shared_smoke`, and `rdr_api_contract`. The offline fake
validator suite passed all 16 tests. No adb or device was used for this build.

## Physical-device and package checks

A second clean build in `analysis/diagnostics-native-validation` passed
`validate_android_arm64.ps1 -RunOnDevice` on a Samsung Galaxy S22 (SM-S901B,
Android 16, API 36, `arm64-v8a`, 4096-byte pages). Static smoke, contract,
shared-library smoke and device file cleanup succeeded together.

`tools/build_diagnostics_apk.py --run-on-device` verified the APK signature,
16 KiB ELF and ZIP alignment, exported symbols, library dependency, launcher
metadata and packaging. Android's shell launched the signed APK's Java class,
which ran the shared smoke, contract and file access checks twice through
JNI. The test removed the temporary APK. The standalone `rdr_posix_disc_test`
also passed on Android, including a forced short read after file truncation.

After the no-install tests, `tools/validate_diagnostics_launcher.ps1 -Install`
installed and started the approved diagnostic app. Android confirmed a focused
and resumed `DiagnosticsActivity` on the S22. The launcher script's 14 offline
tests passed. The visible button and in-app results have not been verified.
The device uses 4 KiB pages. Linux sparse-file coverage above 4 GiB was
cross-compiled on Windows and awaits execution on a Linux host.
