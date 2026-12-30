# Android-facing native foundation

This is a **headless integration harness**, not a bootable/playable port of the
PS2 game. The existing C11 files remain the only implementation of the
verified vertical slices. The public surface is a version-1 C ABI in
`native/android_api.h`; Android applications can load `librdr_android.so` from a
thin JNI wrapper or call it from native code directly.

## Public ABI

- `rdr_runtime_create(body_count, out_handle, out_capacity)` initializes the
  deterministic synthetic scene and frame runtime. It reads no ISO and makes
  no network or emulator calls.
- `rdr_runtime_step(...)` submits IEEE-754 single-precision **bit patterns** for
  delta and three impulses, an optional bounded controller packet (0–20 bytes),
  then advances one synthetic frame. `RdrFrameStats` reports frame count,
  sampled current/previous controller masks and deterministic counters.
- `rdr_runtime_scene_query(...)` invokes the same bounded scene-query pipeline
  used by the synthetic motion service. Its result is `-1` error, `0` miss,
  `1` hit. Query vectors and hit output are arrays of float bit patterns.
- `rdr_runtime_shutdown(&handle, slot_capacity)` releases all owned memory and
  nulls the handle slot; shutting down a null slot is safe.

All buffer capacities, counts, alignments, finite float encodings, and query
budgets are checked. All API calls must be serialized. As with any C ABI, a
caller must supply pointers to actual readable/writable storage of the declared
capacity; arbitrary invalid process addresses cannot be safely probed in C.
The registry rejects handles outside its live set. Discard all handle copies
after shutdown because an allocator can reuse addresses. Guest 32-bit addresses remain data
and are only resolved through checked bus operations; they are never cast to
host function pointers. Errors from a frame invalidate that runtime instance;
query errors discard query scratch, and a later bounded query can be attempted.

## Validation commands

### Windows host

For a serial ISO-free batch of the checks available on the current Windows host,
run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_headless.ps1 -Zig C:\tools\zig\zig.exe
```

`-Zig` and `-CMake` are optional; `ZIG` and the default `cmake` command are
also recognized. The runner performs the host static/shared C ABI smoke and the
optimized public-ABI contract fixture when Zig or Clang is available. With Zig,
it also runs the pose host/ELF check and the Android-target API ELF validator.
CMake/CTest runs when both CMake and host Clang are available. Public API parity
runs only when Zig, Python, Unicorn, and pyelftools are available. An Android
NDK shared-library cross-build runs only when an NDK environment path and CMake
are configured; the runner never requests device execution. Missing optional
dependencies are reported as `SKIP`; any failed check, or a run with no checks
available, exits nonzero. Outputs for the runner's direct contract and API ELF
checks are under `analysis/headless/`.

The runner does not inspect the game ISO or invoke the PS2 image/replay
validators. It uses the same host smoke script documented below when CMake is
absent, and the checks need no network, emulator, or connected device.

For the focused host smoke command alone, install CMake 3.16+ and Zig 0.14.1
(or host Clang). Configure the Zig path with `-Zig` or `ZIG`; CMake is
configurable with `-CMake`. If CMake is absent, the command falls back to a
direct Zig/Clang build and executes the same public-API smoke fixture.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_host_smoke.ps1 -Zig C:\tools\zig\zig.exe
```

The command builds the host shared library and runs `rdr_api_smoke` through the
same exported API. It checks two isolated handles, eight frames, changing and failed
controller reads, query hit/miss/budget-error, malformed values/capacities and
shutdown. It does not require an ISO, emulator, or network.

### Public ABI parity without an NDK

Run `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1`
with Zig, Python 3, Unicorn and pyelftools (the existing ARM test environment).
This rebuilds the host DLL and a freestanding AArch64 fixture, checks the
fixture's four exported symbols and 16 KiB segment alignment, and compares
buffers and return codes for 64 frames, 48 rejected packets, queries and shutdown.
The fixture uses `tests/arm64_fixture_heap.c`, a single-run zero-filled pool
with no recycling. Only the host smoke exercises real allocator teardown.
Keep this pool out of production builds and device tests.

To validate and replay locally sampled button masks:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1 -Capture .\analysis\manual-ab1g39yx
```

The optional directory supplies `scene.csv` and `records.jsonl`. The checker
also requires the project's local `analysis/stage2.bin`. After the 64 baseline
ticks, each sample becomes one digital packet at a fixed 1/64 s synthetic tick.
This tests both implementations' controller histories and frame statistics.
Analog state, exact packet timing, missed inputs and the game scene are absent.

### Android ARM64 cross-compilation

Install Android NDK and CMake, then configure the NDK path using `-Ndk`,
`ANDROID_NDK_HOME`, or `ANDROID_NDK_ROOT`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_android_arm64.ps1 -Ndk C:\Android\Sdk\ndk\<version>
```

The validator supports explicit parameters and environment configuration, with
command-line parameters taking precedence:

- `-Ndk`, then `ANDROID_NDK_HOME`, then `ANDROID_NDK_ROOT`
- `-CMake`, then `CMAKE`, then `cmake` on `PATH`
- `-BuildDir`, then `RDR_ANDROID_BUILD_DIR`, then
  `analysis/build-android-arm64`
- `-Platform`, then `ANDROID_PLATFORM`, then `android-24`

It configures `ANDROID_ABI=arm64-v8a`, builds the shared `librdr_android.so`
and both static- and shared-linked C ABI smoke executables, then checks that
those artifacts were produced. Missing NDK/toolchain or CMake dependencies
report an explicit actionable error. To run both smoke executables on a
connected device (including loading the built shared library), add
`-RunOnDevice` and optionally `-Adb` / `-Serial`.

The separate `tools/validate_android_api.ps1 -Zig C:\path\to\zig.exe` compiles
all API/core sources as an Android-target AArch64 ELF relocatable object without
requiring NDK libc headers; this checks cross-architecture compilation but is
not a substitute for the NDK shared-library link above.

The host CMake test suite includes both a statically linked smoke executable and
`rdr_api_shared_smoke`, which links against `rdr_android` itself. The generated
CMake build directories are under ignored `analysis/` output.
The project does not download packages or require Android Studio.

## Scope and known limitations

- The smoke runtime is a synthetic host-service fixture. It does not boot the
  PS2 executable, load the copyrighted ISO, provide graphics/audio/storage,
  or implement gameplay initialization.
- Runtime collision continues using the recovered sphere proxy. Scene-query
  enumeration and traversal stay bounded and fail closed; unresolved
  `002B1D88` traversal and broadphase callbacks are not wired or reclassified
  as verified.
- Impact is still an explicit absent hook; damage, effects, audio, rendering,
  and gameplay semantics are not guessed.
- The synthetic scene's prepare/notify/post/finish hooks are deliberately
  no-op host fixture services, not replacements for the original game services.
  A production integration must supply verified services before enabling those
  paths. The public ABI does not expose arbitrary callbacks or guest dispatch.
- ARM64 cross-compilation establishes an Android ELF shared library, not
  physical-device execution. Device execution is opt-in with `-RunOnDevice`.
- The C ABI can check nullness, declared capacities, alignment, bounds and float
  encodings, but cannot validate that a non-null caller address is mapped.
