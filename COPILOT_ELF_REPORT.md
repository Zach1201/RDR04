# Offline Android ELF validator report

## Result

Added `tools/check_android_elf.py`, an offline, read-only validator for the Android
AArch64 library and its static/shared C API smoke executables. It uses only
Python's standard library (`struct`, `argparse`, and `pathlib`); `pyelftools` is
not required. It does not load or execute ELF files.

Checks include:

- ELF64, little-endian encoding, current ELF header version, and `EM_AARCH64`.
- The library is `ET_DYN`; both smoke artifacts are `ET_EXEC` or `ET_DYN` (to
  allow Android PIE executables).
- All four public C functions are defined global/weak `STT_FUNC` symbols with
  default visibility in `.dynsym`:
  `rdr_runtime_create`, `rdr_runtime_step`, `rdr_runtime_scene_query`, and
  `rdr_runtime_shutdown`.
- The static smoke executable does not list `librdr_android.so` in
  `DT_NEEDED`; the shared smoke executable must list it.
- All artifacts have `PT_LOAD` segments with a power-of-two `p_align` of at
  least 16 KiB by default, and `p_vaddr`/`p_offset` congruent modulo `p_align`.
  A different positive power-of-two policy can be selected with `--page-size`.
- ELF table/segment bounds, malformed or truncated headers, malformed dynamic
  entries, missing artifacts, and absent required exports/dependencies are
  rejected with a diagnostic and nonzero exit status.

## Invocation and test result

Executed from `C:\Users\Zach\Documents\Random`:

```powershell
py -3.13 -m unittest -v tests/test_android_elf.py
```

Result: **11 tests passed**. The suite builds synthetic ELF files directly in
Python and covers a passing triplet plus truncated/non-ELF input, missing files,
wrong ELF class/endianness/machine/type, missing exports, missing `PT_LOAD`,
bad segment alignment and congruence, both static/shared `DT_NEEDED` mistakes,
an unterminated `PT_DYNAMIC`, and invalid page-size policy. The positive test
also starts the validator CLI as a subprocess and checks its successful output.

For real artifacts, the CLI form is:

```powershell
py -3.13 .\tools\check_android_elf.py `
  --library .\analysis\build-android-arm64\path\to\librdr_android.so `
  --static-smoke .\analysis\build-android-arm64\path\to\rdr_api_smoke `
  --shared-smoke .\analysis\build-android-arm64\path\to\rdr_api_shared_smoke
```

Supply the actual build output paths; `--page-size` defaults to `16384`, and
`--shared-needed` defaults to `librdr_android.so`.

## Remaining gaps

- No actual Android NDK-linked library or smoke binaries were available/checked
  in this run. Thus this is verified against synthetic fixtures, not a claim
  that the project's real link outputs pass. Run the CLI on artifacts from
  `tools/validate_android_arm64.ps1` when available.
- The export scan uses the ELF section table's `SHT_DYNSYM`; an ELF with no
  section table (or extended ELF section numbering) cannot be used to verify
  exports and will be rejected as missing a dynamic symbol table. Dynamic
  dependencies are read from `PT_DYNAMIC` and do not need section names.
- This is a structural ABI/page-alignment check, not a runtime/linker test. It
  does not validate JNI packaging, relocation correctness, unresolved-symbol
  behavior beyond the inspected contract, or behavior on a 16 KiB-page device.

No network, ISO/capture data, emulator, device, native gameplay code, or
scheduling was used.
