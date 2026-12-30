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

## Phase 5 — platform separation

Item 5 is complete for the current headless slice. `android_api.c` owns host
allocation, handle registration and ABI checks. Its private synthetic fixture
supplies dispatch words. Core code owns packet interpretation, guest offsets,
frame scheduling and query behavior; it has no dependency on the Android API
or synthetic seed header. Future services must preserve this dependency direction.

Regression checks: `tools/validate_api_parity.ps1`, `tools/validate_native.ps1`
and `tools/validate_runtime.ps1` (run serially). See `ANDROID_RUNTIME.md`
for the emulation boundary. Full platform services, verified traversal, Android
NDK linking and on-device execution remain open.

## Phase 6 — subsystem validation

Run `powershell -NoProfile -ExecutionPolicy Bypass -File tools/validate_phase6.ps1`
from this workspace. It regenerates the local stage-2 image twice, checks ISO
and archive reads, runs the native and runtime suites, replays all three private
manual recordings through the public ABI, and runs offline validator tests.
Keep this serial because the suites regenerate shared listings. It requires
the local disc, recovered executable, debugger captures and build tools.
`validate_headless.ps1` remains the separate ISO-free smoke check.

The comparisons have different scopes. Loader and archive checks use local
reference bytes. Recovered routines use bounded EE traces, with select PCSX2
captures for live inputs and outputs. Runtime and API replay compare Windows
with emulated ARM64; matching those targets alone cannot establish PS2 parity.
The collision walk and branch probes remain outside runtime dispatch.
`validate_geometry.ps1` includes the live selected-face replay, synthetic
live duplicate and complete six-candidate query replays, 1,000 in-place pose
comparisons and 1,000 owner-chain comparisons. The aggregate also audits
sampling gaps and record-key remaps in all three manual recordings.

The Phase 6 headless regression pass is complete: the aggregate script ran
loader, asset, native, runtime, three manual API captures and offline tests;
its geometry suite passed live broadphase, leaf, slab, candidate and traversal
pairs. This is not a completion of the whole PS2 port or Android runtime.
Remaining Phase 6 work includes live repeat and retained-one outcomes,
nonidentity collision transforms, populated `+40/+50` lists, impact effects,
integrating the checked collision path, and comparing frame/owner scheduling,
input/timing, rendering, audio and storage behavior. Android packaging and
physical-device startup remain separate milestones.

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
The host path and Android-target AArch64 object compile are validated. A full
NDK shared-library build/device run remains open. See `NATIVE_UPDATE.md`,
`ANDROID_RUNTIME.md` and `CHECKPOINT.md` for validation scope and the next
tracing targets.
