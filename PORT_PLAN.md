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

## Recovery status

The local loader emulator recovered a 4,497,384-byte image. The partial EE
disassembler covers the startup path through a probable `main` call.
The C implementations cover child traversal, final clock clamping, registered
dispatch, indexed record traversal, queue insertion, spatial grid updates,
transform snapshots, packed point transforms, the timed body method and
body integration, including the alternative solver, periodic maintenance and
the derived-body constraint pre-service boundary.
They link as an Android ARM64 test library and pass host comparisons against
isolated guest instructions. See `NATIVE_UPDATE.md` and `CHECKPOINT.md`
for validation scope and the next tracing targets.
