# Qwen reconnaissance review

Qwen correctly identified the file as a 32-bit little-endian MIPS PS2 ELF and
confirmed that the first code path is a small loader/decoder stub.

Claims requiring verification:

- The `.rodata` label does not prove that the entire 1.8 MB is compressed game
  code. The section layout may be produced by the original linker/packer and
  needs runtime tracing.
- A `0x00100008` jump target alone does not prove that this is the decompressed
  entry point. It must be matched to the loader's destination writes.
- “CRC validation” and “DMA-like transfers” are hypotheses until the full
  instruction semantics and memory accesses are recovered.
- PS2 graphics are handled by the Graphics Synthesizer (GS), with EE/VU0/VU1
  vector units. A PS1-style GTE should not be used as the porting model.

The immediate technical goal is therefore not Vulkan translation yet. It is to
recover the loader's input/output format and produce a valid memory image of
the next-stage executable. Only then can we classify game code versus engine
code and define the ARM64 replacement boundaries.

## Chapter 1 follow-up: holder and entry loop

Qwen3.5 identified both direct targets in `analysis/holder-2b6f00.txt`.
Checking the actual instructions corrected several parts of its report:

- The `jal` instructions at `002B703C` and `002B7044` set `ra` to
  `002B7044` and `002B704C` (PC + 8). The first delay slot saves `a0`
  in `s0`; the second restores `a0` from `s0`. Both helpers receive the holder.
- `002B720C` skips `002B7298` for nonzero `+8A`. Both paths test the
  body pointer before `002B7234`, then clear `+8A` at `002B723C`.
  The separate function starting at `002B7250` calls through `002B7274`.
- The prior gate description was incorrect. `00458A54` reads a byte
  through the child pointer, and `00458AA4` loads the method word.
  See the corrected gate and branch destinations in `NATIVE_UPDATE.md`.

The holder audit also needs an assembly-level correction. At
`002B7208..002B7218`, `+0x8A` gates the direct call to `002B7298`;
`002B7298` itself is a prepare helper, not an indirect dispatch. It
checks `holder+0x0C` at `002B72A8..002B72AC` before copying body pose
data. The indirect body call at `002B7234` loads slot `+0x20` after
checking the body pointer, and the separate function at `002B7274`
loads slot `+0x28` before calling `002B7060`. The native `step_holder`
span checks are deliberate fail-closed validation; they are not claims
that every corresponding guest path performs an identical span check.
