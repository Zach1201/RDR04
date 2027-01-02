# Host C ABI contract regression suite

## Files changed

- `tests/native_api_contract.c` — new dedicated, ISO-free public C ABI regression fixture.
- `CMakeLists.txt` — adds `rdr_api_contract` and registers `rdr_public_api_contract` for host CTest runs.
- `COPILOT_CONTRACT_REPORT.md` — this validation and coverage report.

The original contract-suite change set did not alter the production
implementation, existing tests, or validators. The later adversarial follow-up
added the runtime invariant and regression test documented below.

## Coverage

The fixture checks create bounds and output-slot capacities; null, foreign-handle,
misaligned and undersized caller inputs; packet sizes/capacities including empty
and maximum 20-byte packets; impulse shape and finite/non-finite IEEE-754 bit
patterns; stats and query output preservation on rejected calls, misses, and
query errors; output canaries with valid oversized backing storage; bounded
query hit/miss/error and retry; interleaved independent handles; rejected-frame
recovery; idempotent shutdown; and eight repeated create/step/shutdown cycles
compared against clean controls. It also confirms finite
zero/subnormal/max-finite input bit encodings where the runtime accepts and
clamps them.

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

## Adversarial stress follow-up

The first Copilot adversarial pass ran 50 executions each of the API contract,
API smoke, record-head query fixture and a focused malformed-head fixture (200
process runs), plus 50 ABI-pointer boundary cycles. It also passed strict
warnings and ASan/UBSan builds. That pass found one real fail-closed gap:
corrupting the manager's declared record-pool count at `+0x24` still allowed a
query hit when the runtime's private count differed.

`native/runtime.c` now rejects that mismatch before broadphase enumeration, and
`tools/query_test.c` permanently covers the rejected call and unchanged output
sentinel. The same patch also keeps the previously checked `+0x34`, `+0xDC`
and `+0xE0` metadata, malformed head/next, duplicate, disabled-record, null,
misaligned and foreign-handle cases fail closed.

Copilot's post-fix pass exercised 29 manager, record, link, pointer and budget
mutations on both hit and miss paths, restoring each mutation and comparing
against baseline results. It ran 100 process executions each of the API smoke,
ABI contract, ASan/UBSan query fixture and ASan/UBSan mutation fixture (400
total), with no sanitizer finding or fail-open result. Strict warning builds,
shared-library smoke and the read-only broadphase validator also passed.
Pointer provenance for a corrupted pointer redirected to a different valid
in-arena object remains outside this fixture's evidence.

An additional Copilot pass ran the sanitized ABI contract in 512 separate
processes and executed 1,793 runtime metadata/link checks with 745 error
recoveries; all passed with unchanged caller sentinels. It also rebuilt the
freestanding ARM64 replay and verified its 16 KiB/no-loader/no-relocation ELF
contract plus the 640-frame host replay. Unicorn was unavailable for this
pass, so that ARM64 binary was not emulated. A relocated motion-hook table was
rejected by the existing `pools()` address pin without publishing stats; this
is fail-closed behavior, not a false hit.

## Defects and remaining gaps

No unresolved reproducible production defect is known after the `+0x24`
invariant fix. An early query-hit assertion used a runtime after stepping it
with a very large finite delta and correctly received a miss; query geometry
assertions now use pristine matched handles and verify deterministic
hit/miss/error behavior without assuming geometry after altered simulation
state.

Remaining gaps:

- Stale handles after shutdown are not retained or probed; the fixture safely
  checks a foreign non-live handle without dereferencing it.
- A failure occurring inside frame execution (as distinct from rejected caller input) and the resulting instance invalidation are not directly forced. Rejected step inputs and recoverable query errors are covered.
- CTest registration and shared-library execution of this new fixture remain unverified here because CMake/CTest are unavailable; the existing static smoke fixture passed via Zig.
