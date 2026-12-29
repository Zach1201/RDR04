# PS2 Loader Analysis - Decoder Stub and Payload

> **Superseded draft.** Use `LOADER_ANALYSIS.md` for measured results.
> The 16-bit input and fixed 256-byte output claims below are incorrect.
> `lbu` reads one byte; 255 is a sentinel. The segment spans 1,823,667
> bytes. `0x100008` is runtime startup, and `0x8005CC` is a delay slot.

**Date:** 2026-12-27  
**Project:** Red Dead Revolver — native Android ARM64 port  
**Focus:** ELF decoder stub at internal offset 0x1600

---

## CONFIRMED FACTS

### 1. ELF Structure (Verified)
| Attribute | Value |
|-----------|-------|
| ELF Type | 32-bit little-endian MIPS (e_machine = 8) |
| Entry Point | 0x00800008 |
| Loadable Segment | Virtual 0x00800000, File offset 0x1000 |
| Segment Size | 1,496 bytes |
| .rodata Section | File offset 0x1600, Size 1,822,131 bytes |

### 2. Entry Point Control Flow (Verified)
```
0x800000-0x800017: Prologue
  - lui a0, 0x80    ; a0 = 0x800000
  - addiu a0, a0, 1536    ; a0 = 0x800600 (internal file offset)
  - lui a1, 0x10    ; a1 = 0x100000 (output buffer)
  - jal 0x800028    ; Call decoder stub

0x800020: Jump target
  - j 0x100008      ; Final game entry (virtual address)
```

### 3. Decoder Stub at 0x800028 (Verified)
- Entry: `90830000  lbu v1,0(a0)` — Reads byte from a0
- Input source: a0 (initially 0x800600 = internal file offset 0x1600)
- Output destination: a1 (initially 0x100000)
- Loop count: 256 iterations (t7 = 255)
- Exits at 0x8005CC via `jr ra`

### 4. Decoder Algorithm (Verified)
The decoder processes 16-bit little-endian input values:

```mips
; For each of 256 bytes:
  lbu v1, 0(a0)        ; Load 16-bit LE value
  addiu a0, a0, 1      ; Advance input pointer
  ; Extract low byte:
  srl v1, v1, 7        ; v1 = (v1 >> 7)
  sll v1, v1, 1        ; v1 = (v1 << 1)
  ; XOR with counter (a1):
  xor v1, v1, a1
  andi v1, v1, 0xFF    ; Mask to 8 bits
  sb v1, 4(sp)         ; Store to temp
  ; Write to output buffer:
  lw v1, 0(sp)         ; Restore
  sb v1, 4(sp)         ; Store result
```

**Key Operations:**
1. Read 16-bit LE value from input
2. Extract low 7 bits (>> 7)
3. Shift left by 1 (<< 1)
4. XOR with running counter
5. Mask to 8 bits
6. Write single byte to output

### 5. Payload at Internal Offset 0x1600 (Verified)
- Location: File offset 0x1600 (virtual 0x800600)
- Size: 1,822,131 bytes
- Type: .rodata (read-only data)
- Decoder reads from this location

---

## HYPOTHESES (Marked as such)

### 1. Compression Format/Algorithm

**Most Likely:** Custom XOR-obfuscated byte-stream with 16-bit packed encoding

**Reasoning:**
- Decoder reads 16-bit values but only uses low 7 bits of each
- This suggests either:
  - Packed data (2 bytes storing 14 bits of info)
  - Or redundant high byte for alignment/padding
- XOR with counter is a common obfuscation technique
- Output size (256 bytes) is much smaller than payload (1.8 MB)

**Alternative:** LZ-like compression with custom header
- The 256-byte output could be a decompressed header/entry point
- Main payload might decompress to larger size
- Decoder might be called multiple times at different offsets

**Less Likely:** Standard formats (deflate, zlib, gzip)
- No standard magic bytes visible in decoder
- Custom bit-manipulation doesn't match standard algorithms

### 2. Output Size

**Confirmed:** 256 bytes from current decoder call

**Possible interpretations:**
1. **Bootstrap code:** 256 bytes of decompressed entry point at 0x100008
2. **Header structure:** Contains metadata for further decompression
3. **Decompression state:** Initial state for multi-stage decompression

**Estimated total decompressed size:** Unknown
- Could be 1.8 MB if 1:1 mapping
- Could be larger if compression ratio applies
- Could be smaller if this is just a header

### 3. Jump Target 0x100008

**Confirmed:** Jump instruction at 0x800020 targets 0x100008

**Interpretation:**
- Virtual address 0x100008 is outside the current segment (0x800000-0x801FFF)
- This suggests:
  - Either a separate segment exists (not visible in current ELF)
  - Or the output is copied to this location
  - Or this is a PS2 memory-mapped location (EE memory?)

**Hypothesis:** The 256-byte decompressed output is placed at 0x100008
as a bootstrap or entry point stub.

---

## ALGORITHM SUMMARY

```
Input:  16-bit little-endian values from offset 0x1600
Output: 256 bytes to offset 0x100000

For i = 0 to 255:
  byte = (input[i] >> 7) & 0x7F
  byte = (byte << 1) & 0xFF
  byte = byte XOR i
  output[i] = byte
```

**Effective transformation:**
- Takes 256 input bytes (from 512 input bits)
- Produces 256 output bytes
- Each output byte depends on position (via XOR with counter)

---

## NEXT STEPS

1. **Read payload bytes at 0x1600** to inspect first bytes for patterns
2. **Determine if decoder is called multiple times** at different offsets
3. **Analyze jump target 0x100008** - verify if separate segment or memory location
4. **Estimate total decompressed size** based on payload structure
5. **Verify Android ARM64 target** - PS2 MIPS to ARM64 translation needed

---

## FILE LOCATIONS

- Extracted ELF: `analysis/SLUS_205.00`
- ELF header: `analysis/elf-header.json`
- Program headers: `analysis/program-headers.json`
- Sections: `analysis/sections.json`
- Startup MIPS: `analysis/startup-mips.txt`
