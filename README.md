# RDR04 — Red Dead Revolver native ARM64 research

This repository contains reverse-engineering notes and a partial native C11
port foundation for Red Dead Revolver, targeting Android ARM64. The runnable
targets are a **headless integration harness** and a **diagnostic APK**. Both
exercise a synthetic runtime through the public C ABI. The game cannot boot yet.

The local PS2 image and emulator are **not required** to configure, build, or run
the ISO-free host tests below. Do not add copyrighted game images or generated
analysis/build outputs to commits.

## Current scope and limitations

- `native/` contains the shared C11 implementation for the recovered vertical
  slices and the version-1 public C ABI in `native/android_api.h`.
- Host fixtures exercise initialization, deterministic frame stepping, controller
  input, bounded scene queries, error handling, and teardown.
- The signed ARM64 diagnostic APK's packaged JNI checks and installed launcher
  have run on a Galaxy S22. The APK also offers an optional read-only trace of
  an explicitly selected local game image through the real native loader.
- The host and Android loader path prepare the recovered stage-2 image. The host
  repository and diagnostic APK contain a bounded, partial EE interpreter,
  caller-owned 32 MiB RDRAM/scratchpad mapping, and synthetic-tested startup
  syscall adapters. Both paths run the actual stage-2 entry through syscalls
  60/61, execute 1,076,083 instructions on the current image, then stop
  at unsupported syscall 64 (`CreateSema`) at `0x003CB224`; neither has run the full game
  image. The diagnostic APK contains no game data and proves no playable
  Android startup. See [`EE_RUNTIME.md`](EE_RUNTIME.md).
- The public diagnostic ABI keeps its sphere proxy. An internal runtime can
  bind a read-only `SceneSource` for checked mesh and nested capsule queries
  during motion. Private callers can supply a holder schedule and bind checked
  impact callbacks. The defaults keep the synthetic holder order and disable
  impacts. Live scheduling, damage and effect behavior remain open.
  See [Phase 6 scope](PORT_PLAN.md#phase-6--subsystem-validation).
- Runtime/API calls must follow the documented C ABI constraints, including
  serialized calls and caller-provided buffers with valid storage and capacity.
  See [`ANDROID_RUNTIME.md`](ANDROID_RUNTIME.md) for API details and limitations.
- Local validation: serial Phase 6 passed with 98 Python tests; the ISO-free
  suite passed 7/7 checks, the latest default Windows CTest run passed 13/13 tests,
  the local NDK ARM64 cross-build
  passed, Android validator offline tests passed 16/16, and launcher offline
  tests passed 14/14. These checks do not establish a playable startup.
  Some Python tests import local helpers from the ignored `analysis/` directory.
  For a GitHub-only checkout, use the [ISO-free host suite](#iso-free-host-build-and-tests).

## Repository map

| Path | Contents |
| --- | --- |
| `native/` | C11 core, runtime, geometry, services, and public Android-facing API |
| `android/diagnostics/` | Offline test activity, JNI bridge and launcher resources |
| `android/posix_disc.*` | Read-only file descriptor adapter for the native `Disc` reader |
| `tests/` | ISO-free C ABI smoke/contract fixtures and validation-script tests |
| `tools/` | Host, Android, native, runtime, and evidence-checking validators |
| `scripts/` | Small decoding/reference and ARM64 emulation helpers |
| `fixtures/` | Checked-in deterministic vector test inputs and expected outputs |
| `analysis/` | Local evidence, captures, generated listings, and build outputs; ignored by Git and not needed for ISO-free host validation |
| `2Zai_Stuff/` | Z.ai handoff and milestone snapshots; current implementation lives under `native/` and `tools/` |
| `.github/workflows/` | ISO-free Windows/Ubuntu host validation workflow |
| Root `*.md` files | Project checkpoint, design notes, investigation reports, and agent task prompts |

## ISO-free host build and tests

### Requirements

- PowerShell 7 (`pwsh`)
- CMake 3.16 or newer and CTest
- Clang or GCC with C11 support
- Ninja only if using `-Generator Ninja`

For Ubuntu/Debian, install the host build tools:

```sh
sudo apt-get update
sudo apt-get install --yes --no-install-recommends clang cmake ninja-build
```

On Windows, install CMake, LLVM/Clang, Ninja, and Visual Studio C++ build tools
(the linker environment is needed by Clang), then run the commands from PowerShell
7.

### Configure, build, and run the portable suite

From the repository root, on Windows or Linux:

```powershell
pwsh -NoProfile -File ./tools/validate_headless.ps1 -HostOnly -Generator Ninja -Compiler clang
pwsh -NoProfile -File ./tests/test_validate_headless.ps1
```

The first command builds the static and shared C ABI smoke executables, contract,
grid, scene, scheduling, impact, EE CPU and EE memory fixtures and, on Linux,
a file descriptor test.
It runs CTest cases
labeled `iso-free`. Tool locations and
output directory can be supplied with `-CMake`, `-CTest`, `-Compiler`,
`-Generator`, and `-BuildDir`; `CC` is used as the compiler fallback. Missing
required tools and failed configure/build/test steps return nonzero with a
specific diagnostic. Android checks are skipped in host-only mode.

The four [Z.ai EE suites](ZAI_EE_VALIDATION_REPORT.md) cover 787 synthetic
scenarios and 43,259 checks. Default expectations record the current runtime,
including known discrepancies. For a diagnostic comparison, configure a
separate host build with `-DZAI_EE_STRICT=ON`. The integer and control-flow
suites currently report 30 and 6 mismatches respectively. See the
[CPU audit](ZAI_EE_CPU_AUDIT.md) before interpreting these as hardware results.

GitHub Actions runs this host suite on Windows and Ubuntu. Its optional Android
cross-build runs only when `ANDROID_NDK_HOME` or `ANDROID_NDK_ROOT` is configured;
it does not run tests on a device.

### Additional Windows checks

The extended Windows headless runner can run available Zig/Clang, API contract,
ARM64 object/parity, and optional Android checks:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ./tools/validate_headless.ps1 -Zig C:/tools/zig/zig.exe
```

When host `clang` is unavailable, the extended Windows runner can build the
host CTest fixtures with `zig cc` and Make, `llvm-ar` and `llvm-ranlib` from
the configured NDK. It uses a separate `analysis/headless/cmake-host-zig`
cache. With the local Windows tools and Zig in its default temporary folder:

```powershell
$env:ANDROID_NDK_HOME = (Resolve-Path android_tools/android-ndk-r30).Path
powershell -NoProfile -ExecutionPolicy Bypass -File tools/validate_headless.ps1 -CMake (Resolve-Path android_tools/cmake-4.5.2-windows-x86_64/bin/cmake.exe).Path
```

For only the host public-API smoke test, use:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ./tools/validate_host_smoke.ps1 -Zig C:/tools/zig/zig.exe
```

Other focused checks include `tools/validate_native.ps1`,
`tools/validate_runtime.ps1`, `tools/validate_geometry.ps1`, and
`tools/validate_vector.ps1`. They require their documented compiler and/or local
reference inputs. The broader Phase 6 and captured-game validations may depend on
local disc-derived data and captures; they are separate from the clean ISO-free
host suite. `tools/validate_scene_broadphase.ps1` runs the compatible
broadphase/index/traversal evidence checks used by `validate_runtime.ps1`.
See [`PORT_PLAN.md`](PORT_PLAN.md) and
[`ANDROID_RUNTIME.md`](ANDROID_RUNTIME.md) before running them.

### Private per-body comparison

The local pool capture contains entry and return snapshots for three body
constructors. To check all 108 words per body and the six debugger panes:

```powershell
py -3 -B tools/check_body_state.py --verify-pool --arm64 analysis/body-s7kb96z1
```

This uses Zig, Pillow, Unicorn and pyelftools. `validate_phase6.ps1` includes
the check when that directory exists. For other paired calls, pass a
`body_state.jsonl` file without `--verify-pool`; `--help` describes the
format. Omitting `--arm64` runs the host comparison alone. The live sample
covers initialization. Motion integration still needs paired observations.

## Android ARM64 cross-build

Install the Android NDK and CMake. Set `ANDROID_NDK_HOME` (or
`ANDROID_NDK_ROOT`) to the NDK directory, then run from the repository root:

```powershell
pwsh -NoProfile -File ./tools/validate_android_arm64.ps1 -Ndk "$env:ANDROID_NDK_HOME" -CMake cmake
```

The validator configures `arm64-v8a` (default Android API level 24), builds
`librdr_android.so`, both smoke executables and the API contract test, and checks
the generated artifacts. Use `-Platform`, `-BuildDir`, `-CMake`, or the matching
environment variables to select another API level, build location, or tool path.
Missing NDK/CMake dependencies produce an actionable error. `-RunOnDevice`
uses ADB to run all three executables in a unique temporary directory and
clean up afterward. The default build runs offline.

## Diagnostic APK (Windows)

```powershell
py -3 -B tools/build_diagnostics_apk.py
```

The output is `analysis/diagnostics/rdr04-diagnostics-arm64.apk`. The script
uses the local `android_tools/` copies of NDK r30, CMake 4.5.2, Android Studio's
JBR and platform-tools, plus the SDK under `ANDROID_HOME` or
`%LOCALAPPDATA%\Android\Sdk` (Platform `android-37.0`, Build-Tools `36.0.0`).
Use `--help` for path overrides. The NDK supplies GNU Make. No Gradle download
or game data is needed. The generated `analysis/diagnostics/diagnostics-debug.p12`
is a local test key with a public debug password. Keep it private and use it
only for diagnostics. Deleting it changes the signature on the next build.

The builder checks the ARM64 exports, shared-library dependency, 16 KiB
alignment, APK signature, launcher, permissions and payload before replacing
the previous APK. The application requests no permissions. **Run checks**
executes five checks on a worker thread: runtime smoke, API contract, scheduled
collision, file access and Android services. The first two use `librdr_android.so`.
The scheduled test links the core privately in the JNI bridge. The file test generates a small
temporary fixture with two archive entries, opens it read-only via Android,
checks plain and compressed reads through the native `Disc` interface, then
deletes the fixture. The activity also checks generated key transitions,
monotonic time, offscreen pixels, a silent PCM buffer, a disposable cache
file and (API 26+) haptic effect construction. The optional **Trace real-image
startup** button opens Android's document picker only after explicit user
selection. It borrows a read-only descriptor, runs the real ISO/ELF loader on a
  worker, prepares stage-2 memory, and executes the bounded path through
  syscalls 60/61. It stops fail-closed at unsupported syscall 64 at
  `0x003CB224`, without fabricating a service result or thread state. It does
  not request storage permissions, copy the image, write it, or provide a game
  loop. The generated `Run checks` fixtures never open user files.

To test the package over USB **without installing it**, add `--run-on-device`
and optionally `--serial SERIAL`. This uses Android's `app_process64` shell
tool on the connected ARM64 device. It runs the generated JNI checks twice,
including fail-closed rejection of a malformed boot-image fixture, and removes
its temporary APK copy. This verifies DEX and JNI execution under the shell
user. The local-image picker requires the updated installed activity. See
[launcher verification](android/diagnostics/LAUNCHER.md) for installation and
launcher behavior.

## Parallel-work boundaries

Check the current task prompt/checkpoint before overlapping agent work; the
repository prompt files are the source for the active task assignments.

- **Z.ai:** bounded collision/broadphase evidence recovery, including the
  `002BD528` category contract and `002ACA90` traversal evidence. Do not guess
  unresolved callbacks or wire them into runtime behavior without evidence.
- **Qwen:** read-only audit of the unresolved `002B1D88` traversal helper. Do not
  duplicate or edit its audit/task report, and do not connect the helper to
  runtime behavior based on incomplete evidence.
- **Copilot:** Android/host integration, C ABI/build/validation, and focused
  robustness or documentation work. Preserve fail-closed semantics and avoid
  duplicating Z.ai/Qwen collision investigations.

For all parallel work, keep evidence-backed changes narrow, preserve existing
behavior, report validation and remaining gaps, and do not commit or push unless
explicitly requested.

## More information

- [`ANDROID_RUNTIME.md`](ANDROID_RUNTIME.md) — public ABI, build/validation
  details, and limitations
- [`CHECKPOINT.md`](CHECKPOINT.md) — current project checkpoint
- [`PORT_PLAN.md`](PORT_PLAN.md) — port approach and validation scope
- [`COPILOT_LEAD_PROMPT.md`](COPILOT_LEAD_PROMPT.md),
  [`ZAI_LEAD_PROMPT.md`](ZAI_LEAD_PROMPT.md), and `QWEN_REVIEW.md` — agent work
  boundaries and investigation context
