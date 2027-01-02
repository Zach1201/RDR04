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

### Portable ISO-free host validation (Windows/Linux)

The portable path uses only the CMake host targets and their CTest suite. It
requires PowerShell 7 (`pwsh`), CMake 3.16+, CTest, and a C11-capable Clang or
GCC compiler. It does not invoke Python, inspect the ISO, or require an emulator.

```powershell
pwsh -NoProfile -File .\tools\validate_headless.ps1 -HostOnly -Generator Ninja -Compiler clang
pwsh -NoProfile -File .\tests\test_validate_headless.ps1
```

On Ubuntu, install the host tools with:

```sh
sudo apt-get update
sudo apt-get install --yes --no-install-recommends clang cmake ninja-build
```

On Windows, install LLVM, Ninja, CMake, and the Visual Studio C++ build tools
(needed by Clang for linking), then run the commands above from PowerShell 7. `-CMake`, `-CTest`, `-Compiler`, `-Generator`, and `-BuildDir`
allow non-default tool locations/configuration. The runner builds the static and
shared C ABI smoke fixtures plus the contract fixture, then runs only CTest cases
labeled `iso-free`; failures include the check name and child exit code. Android
checks are explicitly skipped in `-HostOnly` mode.

GitHub Actions runs this host suite on Windows and Ubuntu. Its Android ARM64
cross-build step runs only if `ANDROID_NDK_HOME` or `ANDROID_NDK_ROOT` is
configured; otherwise it reports a skip. Device execution is never requested.

### Windows extended host suite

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
- `-Generator` explicitly selects a CMake generator when requested

On a clean Windows build with no explicit `-Generator` or `CMAKE_GENERATOR`,
the validator selects `MinGW Makefiles` and the NDK's
`prebuilt\windows-x86_64\bin\make.exe` when present. It leaves CMake's generator
alone when one is explicitly selected or the build directory already contains a
`CMakeCache.txt`. It configures `ANDROID_ABI=arm64-v8a`, builds the shared
`librdr_android.so`, static- and shared-linked C ABI smoke executables, and the
`rdr_api_contract` executable, then checks that all four artifacts were
produced. Missing NDK/toolchain or CMake dependencies report an explicit
actionable error. `-RunOnDevice` opts in to running the static smoke, contract,
and shared-library smoke executables via adb; optionally pass `-Adb` / `-Serial`.

The separate `tools/validate_android_api.ps1 -Zig C:\path\to\zig.exe` compiles
all API/core sources as an Android-target AArch64 ELF relocatable object without
requiring NDK libc headers; this checks cross-architecture compilation but is
not a substitute for the NDK shared-library link above.

### Physical-device validation

The Samsung Galaxy S22 (SM-S901B, Android 16, API 36, `arm64-v8a`, 4096-byte
pages) passed the static/shared smoke checks, contract executable and packaged
JNI checks via ADB. The updated APK's JNI checks (runtime, contract, scheduled
scene, file adapter and generated malformed-image rejection) passed twice using
`app_process64`; the temporary APK copy was removed. The already-installed
launcher was also started without reinstalling or changing app data. Filtered
launcher and loader-boundary logs are saved under
`analysis/diagnostics/device-*-*.log`.

The updated activity adds an opt-in document picker that passes a selected
read-only file descriptor to the native boot loader and bounded EE path. The
connected S22 accepted the signed APK and a real 2.34-GB ISO. Device evidence
shows stage-2 execution through 1,076,083 instructions, with syscall 60/61
handling and a fail-closed stop at syscall 64 (`0x003CB224`). The captured log
is `analysis/diagnostics/device-ee-stage2.log`. This does not prove a game boot,
thread scheduling, or a game-loop address. See
[README.md](README.md#diagnostic-apk-windows) for the build command and scope.
An independent clean repeat is saved as
`analysis/diagnostics/device-ee-stage2-repeat.log`; its five startup/EE records
match the first run after timestamp and process-ID normalization.
The formal launcher validator and Android NDK device checks also pass on the
same S22: static public-ABI smoke, public-ABI contract, and shared-library
smoke. Temporary test executables are removed after each run.

### File descriptor adapter

`android/posix_disc.c` borrows a read-only regular descriptor and exposes a
bounded region through `Disc`. The owner keeps the file open and stable until
the synchronous reads finish. The adapter checks the slice against `fstat`,
uses 64-bit `pread` to preserve the cursor, retries up to eight interrupts
and stages each read privately until it has all requested bytes. Reads above
16 MiB fail. Archive decompression still uses separate scratch and output
buffers; discard the decoded output on any failure.

The diagnostic bridge links the existing archive helpers privately. Its
Java fixture generates a small volume inside an offset file region and checks
one plain and one raw-DEFLATE entry. It also checks malformed streams, invalid
ranges, truncated extents, writable descriptor rejection and cursor preservation.
This tests local regular files. It does not cover document providers, game
startup, save storage or real disc access on Android.

The host CMake test suite includes both a statically linked smoke executable and
`rdr_api_shared_smoke`, which links against `rdr_android` itself. The generated
CMake build directories are under ignored `analysis/` output.
The project does not download packages or require Android Studio.

## Scope and known limitations

- The smoke runtime is a synthetic host-service fixture. It does not boot the
  PS2 executable, load the copyrighted ISO, provide graphics/audio/storage,
  or implement gameplay initialization.
- Public handles select the sphere proxy and checked `+0/+6` record heads.
  The private C runtime also accepts a host-owned `SceneSource`. It borrows
  stable memory for checked `+0/+6` and `+20` lists, guest transforms, mesh
  traversal and the observed nested capsule layout. The direct query uses
  the supplied filters. Scheduled motion supplies the `00468D98` filters.
  Manager lists and the 44-byte result are staged privately. The observer
  receives provisional diagnostics; only a successful final hit commits output.
  Unsupported selected `+44/+54` sources, traversal repeats and a retained
  hit on a zero walker return fail closed. No guest bus crosses the public ABI.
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
