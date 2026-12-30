# Host C ABI contract regression suite

## Files changed

- `tests/native_api_contract.c` — new dedicated, ISO-free public C ABI regression fixture.
- `CMakeLists.txt` — adds `rdr_api_contract` and registers `rdr_public_api_contract` for host CTest runs.
- `COPILOT_CONTRACT_REPORT.md` — this validation and coverage report.

No production implementation, existing test, or validator was changed.

## Coverage

The fixture checks create bounds and output-slot capacities; null and undersized caller inputs; packet sizes/capacities including empty and maximum 20-byte packets; impulse shape and finite/non-finite IEEE-754 bit patterns; stats and query output preservation on rejected calls, misses, and query errors; output canaries with valid oversized backing storage; bounded query hit/miss/error and retry; interleaved independent handles; rejected-frame recovery; idempotent shutdown; and eight repeated create/step/shutdown cycles compared against clean controls. It also confirms finite zero/subnormal/max-finite input bit encodings where the runtime accepts and clamps them.

All declared capacities used with non-null storage are backed by actual storage. The test does not assume unique allocation addresses and discards handles after shutdown.

## Commands and outcomes

Using the already-present Zig 0.14.1 host compiler and isolated output directory `analysis/copilot-contract`:

```powershell
$zig = 'C:\Users\Zach\AppData\Local\Temp\opencode\zig-x86_64-windows-0.14.1\zig.exe'
$sources = @('native\assets.c','native\geometry.c','native\grid.c','native\inflate.c','native\lifecycle.c','native\pose.c','native\runtime.c','native\simulation.c','native\update.c','native\vector.c','native\android_api.c','tests\native_api_contract.c')
& $zig cc -std=c11 -O2 -DNDEBUG -Wall -Wextra -Werror -ffp-contract=off -Inative $sources -o analysis\copilot-contract\rdr_api_contract_release.exe
& analysis\copilot-contract\rdr_api_contract_release.exe
```

**PASS** — optimized release build (`-O2 -DNDEBUG`) compiled with warnings as errors and the contract fixture passed.

The same source list also passed with `-O0` and no `NDEBUG`, outputting `analysis\copilot-contract\rdr_api_contract_debug.exe` (**PASS**). The existing smoke fixture was independently compiled at `-O2 -DNDEBUG` with the same library sources and `tests\native_api_smoke.c`, outputting `analysis\copilot-contract\rdr_api_smoke_release.exe` (**PASS**).

CMake/CTest execution is **BLOCKED**: `Get-Command cmake` and `Get-Command ctest` both found no executable in this environment. The registered CTest target therefore could not be configured or run here; direct Zig compile/run validation succeeded instead.

## Defects and remaining gaps

No reproducible production defect was found. An early query-hit assertion used a runtime after stepping it with a very large finite delta and correctly received a miss; query geometry assertions now use pristine matched handles and verify deterministic hit/miss/error behavior without assuming geometry after altered simulation state.

Remaining gaps:

- Alignment rejection is not exercised: manufacturing a misaligned typed object pointer for the call can itself violate portable C alignment rules. The fixture otherwise uses naturally aligned objects.
- Forged or stale non-null handles are not tested; the API documentation says to discard handle copies after shutdown, and arbitrary address probes would not be a safe portable test.
- A failure occurring inside frame execution (as distinct from rejected caller input) and the resulting instance invalidation are not directly forced. Rejected step inputs and recoverable query errors are covered.
- CTest registration and shared-library execution of this new fixture remain unverified here because CMake/CTest are unavailable; the existing static smoke fixture passed via Zig.
