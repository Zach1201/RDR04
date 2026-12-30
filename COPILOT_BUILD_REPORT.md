# Copilot build report

## Android ARM64 validator

Added an offline PowerShell test harness for `tools/validate_android_arm64.ps1`, with a synthetic NDK toolchain marker and fake CMake/adb commands. The doubles only write local logs and synthetic build artifacts; they do not invoke a compiler, adb, network, ISO, device, or installer.

The validator now rejects ambiguous expected artifacts instead of silently selecting the first recursive match.

### Test results

Command:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\test_android_validator.ps1
```

**12 passed, 0 failed.** Covered explicit and environment NDK/CMake selection, environment fallback, paths containing spaces, platform validation, missing NDK/toolchain/CMake/adb/artifacts, configure and build errors, duplicate artifacts, adb opt-in, serial forwarding on every adb call, and simulated adb push/device-smoke failures.

Python unittest discovery was attempted with `python -m unittest discover -v`, but the Python app-execution alias reported Python unavailable. CMake, Clang, GCC, and Zig are also unavailable in this environment, so the repository's compiler/CMake validation scripts could not be run. ISO-based checks and opt-in physical-device checks were intentionally not run to honor the offline/no-device constraints.

No real adb, network, ISO, Android device, or installer was used.
