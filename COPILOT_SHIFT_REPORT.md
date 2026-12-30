# ISO-free headless validation shift report

## Scope reviewed

Reviewed `COPILOT_CONTRACT_REPORT.md`, `COPILOT_LEAD_PROMPT.md`, `ANDROID_RUNTIME.md`, the host smoke/API parity/Android ELF validators, and the CMake test registrations. The contract report records successful direct Zig release/debug contract runs and a direct host smoke run; CMake/CTest was previously blocked because CMake was unavailable.

The workspace reports no Git repository, and `git` is not installed here, so an authoritative pre-existing changed-file list could not be collected. This shift is limited to the requested headless runner, its test, documentation, this report, and generated validation outputs.

## Changes

- Added `tools/validate_headless.ps1`, an ISO-free serial runner for the host static/shared smoke, optimized public ABI contract fixture, pose host/AArch64 ELF fixture, API/core AArch64 ELF check, optional CMake/CTest, optional ABI parity, and optional Android NDK shared-library build. Optional dependencies produce explicit `SKIP` messages; failed checks and a run with no runnable checks exit nonzero. It never requests device execution.
- Added `tests/test_validate_headless.ps1` for success, nonzero child exit, thrown-error handling, and no-check process exit behavior.
- Updated `ANDROID_RUNTIME.md` with the runner command, conditions, skip/failure semantics, and output location.
- No ISO, assets, emulator/device files, network configuration, or native gameplay implementation were edited by this shift.

## Verification status

Pending final bounded rerun. An initial run verified the host smoke, contract fixture, pose fixture, and API/core AArch64 ELF validator, and reported the expected CMake/CTest, parity-dependency, and NDK skips. Its optional Python dependency probe exposed Windows PowerShell 5 stderr behavior; the probe was revised to suppress expected missing-module stderr while retaining the exit status. The revised full run was launched serially with a 600-second foreground bound and is still running in the background as of this report draft. Do not treat that rerun as passed until its exit and output are recorded below.

The direct runner tests passed before the final process-level no-check assertion was added; that final test invocation is also pending.
