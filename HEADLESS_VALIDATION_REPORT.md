# ISO-free headless validation workflow update

## Changes

- `tools/validate_headless.ps1` now has a portable `-HostOnly` path for PowerShell 7 on Windows/Linux. It resolves explicit tool paths or PATH commands, supports `CC`, CMake/CTest/compiler/generator/build-directory overrides, runs CMake configure/build and only the `iso-free` CTest label, reports named failures with child exit codes, and exits nonzero for missing tools or failed checks. Android work is explicitly skipped in this mode.
- `tests/test_validate_headless.ps1` now checks executable resolution, child exit handling, and the actionable missing-CMake failure without assuming Windows PowerShell paths.
- `CMakeLists.txt` labels the public API smoke and contract tests `headless;iso-free` and applies a timeout.
- `.github/workflows/headless.yml` runs ISO-free CMake/CTest validation on Windows and Ubuntu. Android ARM64 build is attempted only when `ANDROID_NDK_HOME` or `ANDROID_NDK_ROOT` is configured; otherwise the workflow emits a notice and skips it. Device execution is not requested.
- `ANDROID_RUNTIME.md` documents portable and extended Windows validation paths.

## Validation performed

- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\test_validate_headless.ps1` — **PASS**. It exercised synthetic success, nonzero exit, thrown-error handling, missing-command resolution, and the host-only missing-CMake diagnostic (exit code 2).
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_headless.ps1 -Zig "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe" -CMake headless-missing-cmake` — **PASS**, 5 checks run, 0 failures. Host smoke, C ABI contract, pose/ELF, and API ELF checks passed. CMake/CTest was skipped because CMake was unavailable; Android NDK build was skipped because the NDK environment was unset; public API parity passed.
- `git diff --check` — **PASS**.

A real `-HostOnly` CMake/CTest configure/build could not be run locally because this machine has no CMake or CTest executable. The new CI matrix installs the required host tools before running that path. No ISO, emulator, device, or generated build artifact was added to the repository. No native gameplay or collision behavior was changed.
