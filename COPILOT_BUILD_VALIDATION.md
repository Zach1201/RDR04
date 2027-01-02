# Build workflow validation (2026-12-30)

## Scope

Reviewed the current Android/host build path in `CMakeLists.txt`,
`tools/validate_host_smoke.ps1`, `tools/validate_android_arm64.ps1`,
`tools/validate_headless.ps1`, and `ANDROID_RUNTIME.md`, alongside the native C11
source list and native/runtime validators.

The repository already has configurable CMake, Zig/Clang, Android NDK, Android
API level, and build-directory inputs. The host smoke validator falls back to a
direct host compiler build when CMake is missing, while the Android validator
fails with an actionable message if the NDK or CMake is unavailable. No native
source or build-logic changes were needed for this validation pass.

## Commands and results

- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_host_smoke.ps1 -Zig "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe"` — **PASS**. The direct Zig path built and ran static/shared public C ABI smoke checks and compiled the Android-target AArch64 API/core ELF object.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\test_android_validator.ps1` — **PASS**, 12 passed, 0 failed. This offline harness checks NDK/CMake argument and environment selection, missing dependencies/toolchain files, paths with spaces, platform validation, build failures/artifact checks, and opt-in adb handling.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_native.ps1 -Zig "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe"` — **PASS**. The full native validator completed, including host and emulated ARM64 fixtures.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_runtime.ps1 -Zig "$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe"` — **PASS**. Replay and scene-query checks passed, including emulated ARM64 parity.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_android_arm64.ps1` — **BLOCKED as expected**: exit code 1 with the actionable message to install the Android NDK and pass `-Ndk` or set `ANDROID_NDK_HOME`/`ANDROID_NDK_ROOT`.

CMake/CTest and a real NDK cross-link could not be run: neither CMake nor an
Android NDK is installed/configured in this environment. The Android validator's
missing-dependency behavior is covered by its offline test harness. No physical
device was used. The working tree's pre-existing implementation was left
unchanged; this report is the only file added in this pass.
