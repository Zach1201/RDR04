# Public API parity validation report

## Result

Added an opt-in, deterministic extended mode to the public Windows/emulated
AArch64 parity check. Existing baseline and `-Capture` behavior remain the
default; the extended pass runs afterward in the same process and serially.

The fixed packet sequence is limited to 10 frame steps. It uses legal 0-, 4-,
8-, and 20-byte packet sizes, repeats inputs, changes packet formats while
repeating controller masks, resets state with a zero-size packet, and checks
that later input recovers. Additional query cases cover hit, miss, budget
error, a successful retry after error, repeated hit, and miss after hit.

Mismatch errors identify the operation/case and implementation. Byte mismatches
also report the first differing offset, actual/expected byte (or end of
buffer), and buffer lengths.

## Validation performed

- `py -3 -B tests/test_api_parity.py` — 6 offline standard-library unit tests
  passed, including deterministic legal packet generation, query outcomes, and
  value/byte mismatch diagnostics.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1`
  — host smoke, Android-target compile check, and baseline Windows/emulated
  ARM64 parity passed.
- `powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1 -Extended`
  — the same baseline checks and all 10 extended packet steps / 9 total
  baseline-plus-extended query cases passed.

Both parity runs used the existing local compiler and emulator dependencies,
required no network or ISO, and exercised only the synthetic API fixture. No
manual capture was replayed. The build updated the normal ignored outputs under
`analysis/`.

## Use

```powershell
# Existing baseline invocation
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1

# Baseline plus deterministic extended cases
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1 -Extended

# Capture replay remains available, optionally combined with extended mode
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_api_parity.ps1 -Capture .\analysis\<capture-directory> -Extended
```
