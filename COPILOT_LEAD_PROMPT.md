# Copilot lead task — Android ARM64 integration and reproducible runtime

You are the primary implementation engineer for the Red Dead Revolver native
Android ARM64 port. You have the repository checkout from GitHub. Work
autonomously and make a coherent, reviewable implementation. Do not commit,
push, reset, or discard unrelated work.

## Existing parallel work

- Qwen is auditing the unresolved `002B1D88` traversal helper. Do not duplicate
  or edit that audit.
- Z.ai is auditing collision/broadphase evidence. Do not invent or wire
  unresolved collision callbacks.
- Preserve the current fail-closed scene-query and native update semantics.

## Read first

- `CHECKPOINT.md`
- `PORT_PLAN.md`
- `GAME_LOOP.md`
- `NATIVE_UPDATE.md`
- `UPDATE_PATH.md`
- all files under `native/`
- `tools/validate_native.ps1`
- `tools/validate_runtime.ps1`
- `tools/validate_services.ps1`
- `tools/validate_lifecycle.ps1`

## Mission: build the runnable Android-facing foundation

Take the larger integration task: make the verified native vertical slices
buildable and exercisable as a real Android ARM64 target without claiming that
the whole PS2 game already boots.

1. Add a minimal, clean Android NDK/CMake project for the native sources. Build
   a shared library for `arm64-v8a` and a host-compatible test target where
   practical. Keep the existing C11 sources as the single implementation; do
   not fork logic into a second implementation.
2. Add a small JNI or C ABI boundary that exposes deterministic initialization,
   frame/update stepping, controller input submission, scene-query invocation,
   and lifecycle/shutdown. Validate all pointers, sizes, capacities, float
   bits, budgets, and return codes at the boundary. Never cast guest addresses
   to host function pointers.
3. Add a deterministic Android smoke harness or instrumentation-ready test
   path that can run with synthetic host services and the existing fixtures.
   It must verify initialization, repeated frame stepping, input changes,
   query hit/miss/error behavior, and clean teardown. It must not require the
   copyrighted ISO at build time.
4. Add build/validation scripts and concise documentation for Windows host
   validation and Android ARM64 cross-compilation. Make toolchain paths
   configurable through arguments/environment rather than hard-coded.
5. If a missing runtime service prevents a real implementation, create an
   explicit interface/stub that fails closed and document it. Do not implement
   graphics, audio, impact, damage, effects, or gameplay semantics by guessing.
6. Keep the project’s current result conventions (`-1` error, `0` miss,
   `1` hit), bounded traversal budgets, checked memory access, and atomic
   publication guarantees. Preserve deterministic replay output.

## Acceptance criteria

- The existing validation suite still passes:
  `tools/validate_native.ps1` (including its dot-sourced lifecycle cases),
  `tools/validate_runtime.ps1`, `tools/validate_services.ps1`, and the
  relevant geometry/vector checks. `validate_lifecycle.ps1` is a helper
  consumed by `validate_native.ps1`, not a standalone entry point.
- A documented command builds the Android `arm64-v8a` target when the Android
  NDK is available, and reports a clear actionable error when it is not.
- A documented host smoke command exercises the same public boundary and
  passes without an ISO, emulator, or network access.
- The new API rejects malformed input without out-of-bounds writes and can be
  called repeatedly after initialization and before shutdown.
- No unresolved helper is promoted to “verified” merely because the wrapper
  compiles.

## Deliverables

- Implement the integration, tests, scripts, and documentation.
- Add a short `analysis/` or root report naming the public API, build commands,
  tested architectures, and known limitations.
- Report every changed file and exact validation output.
