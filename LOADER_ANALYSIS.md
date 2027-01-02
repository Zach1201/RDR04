# First-stage loader analysis

The startup stub has now been decoded with the local MIPS helper.

## Confirmed data flow

- At entry, `a0 = 0x00800600`. Through the ELF segment mapping, this points
  to the payload beginning at executable file offset `0x1600`.
- `a1 = 0x00100000`.
- The routine at `0x00800028` copies/decodes data from `a0` into memory
  beginning at `0x00100000`.
- The first payload byte is copied to the output before the main loop.
- The routine maintains a bit/control state on the stack and repeatedly reads
  input bytes, XORs them with a changing counter/key byte, and rotates bits.
- It has a back-reference path:
  - computes `output_cursor - distance`
  - copies a run of bytes from that prior output location
- It also has a literal-byte path that XOR-decodes an input byte and writes it
  directly to the output.
- The function returns a byte count (`t0 - t5`) in `v0`.

## Interpretation

This is strongly consistent with a custom LZ-style dictionary decoder with an
obfuscation/XOR layer and bit-packed control flags. It is not safe to label the
payload as zlib, gzip, or a standard archive based on its header; its measured
byte entropy is approximately 8 bits/byte and it has no standard compression
magic.

## Recovery results (2026-12-27)

The extracted ELF matched all 1,828,068 bytes at ISO sector 387 (2048-byte
sectors). The emulator maps just the ELF load segment into 32 MiB of RAM,
runs from the ELF entry through the final jump delay slot, and stops before
executing stage 2. Its 32-bit register model is limited to this stub.

- 144,359,306 instructions including executed delay slots.
- Byte reads consumed `[0x00800600,0x009BD3B3)` sequentially (1,822,131 bytes).
  Another 4,031,230 reads referenced previously written output.
- Writes outside the stack frame were contiguous at `[0x00100000,0x00549FE8)`.
  The observed count, `t0 - t5`, and `v0` all equal 4,497,384.
- `jr ra` at `0x008005C8` restores control to `0x00800020` after the stack
  adjustment in its slot. The next jump reaches `0x00100008`.
- `analysis/stage2.bin` is a raw memory image. Subtract `0x00100000` from
  virtual addresses for file offsets. Two fresh runs matched SHA-256
  `D1756FECA6C1C4574AFC28B40A718EF68963C40A8B2AD019E880BC8F4ABCFC91`.
  This is a local regression baseline; no independent PS2 RAM capture was used.

## Native loader and stage-2 boundary

`native/loader.c` reads the US ELF via `iso_find` and the bounded `Disc`
interface. A private 16-byte stack frame, sequential source cursor and
already-produced output delimit the stub's accesses. The instruction cap
is 500 million. `tools/boot_test.c` compares all 4,497,384 output bytes
against the separately generated C# image after 144,359,306 instructions.
The host checks the reference revision before use. `BootImage` borrows
the scratch buffer and is published only on a complete return and entry jump.

`prepare_boot_memory` applies the verified initial memory stores and reports
the first service request at `00100184`. The loop stores **before** comparing
and increments in the delay slot, so the final quadword starts at `007A26D0`
and the exclusive end is `007A26E0`. Windows checks that loop independently;
emulated ARM64 compares the full guest buffer and request against the expected
layout. The ARM64 comparison starts with the locally recovered image. The
private host fixture then runs a separate synthetic frame. It supplies no
guest thread, stack return value or heap service.

## Static checks of stage 2

The entry clears a word at `0x004F6D00`, then initializes EE integer and
floating-point state. At `0x00100128` it prepares a quadword clearing loop
starting at `0x0054A000`, the next 64-byte boundary after the image, comparing
against `0x007A26CC`. This is consistent with BSS initialization. The code
sets `gp = 0x00551FF0` and issues syscalls 60 and 61 (SetupThread and
SetupHeap), taking `sp` from the first return value.

After two calls and `ei`, startup chooses an argument block and passes its
first word and the address of the next word to `0x00199218`. That function
saves the arguments at `0x004F7950` and `0x004F7954` and clears 4096 words
of EE scratchpad at `0x70000000`. This supports a `main(argc, argv)`
interpretation. See `GAME_LOOP.md` for the outer loop and exit paths.
