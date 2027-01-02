# Update path: EE timing, controller input, and dispatch

Reproduce with `tools/trace_game_loop.ps1` against the local stage 2 image.
The addresses below are virtual. Static paths describe possible execution;
the tests run only isolated instruction sequences.

## Controller producer

`00236568` calls `00142218`, which calls `00143658` before walking three
optional callback slots at `0079EE50`. The poller visits two or four records
at `0073B780` with stride `0x1C0`. `00143388` checks record `+174` and
requires status 7 from `00142E68` to enter `001431B0`. On the read path,
`00143204` calls the probable libpad read at `003C8BA0` with port and slot
from `+160/+164` and shared packet buffer `0073BE80`. All offsets are hex.

| Record offset | Observed use |
|---|---|
| `140..143` | Header, mode and two active-low button bytes |
| `144..147` | Four stick bytes copied for non-digital modes |
| `148..153` | Twelve pressure bytes when `(mode & 0x79) == 0x79` |
| `178` | Pressure-data flag |
| `17C` | Current mask: `~((packet[2] << 8) | packet[3]) & 0xFFFF` |
| `188` | Previous mask on successful read |

Failure clears both masks and sets the two button bytes to `FF`. The test
injects the read result at `0014320C`, skips the intervening actuator path,
and runs through the store at `0014336C` on success. Modes `41`, `73`, `79`
copied 4, 8, 20 bytes respectively. Synthetic bytes `FE BF` produced `0140`.
No hardware or IOP transfer was exercised.

### Exit sample banks

The jump table at `00518560` separates type 0 (`001423A4`, selected bank
byte converted to 0 or 255) from types 6/7 (all/any button mask), 8
(pressure), and 9 (stick). The pad records therefore have their own input
path. No physical key or button can yet be assigned to the exit test.

`analysis/bank-candidates.txt` lists aligned address calculations and stores
matching the low halves of `0079E010`, `0079E018/19` and `0079E118/19`.
The matching `sw` at `003CCDD8` uses `lui at,0x1001`, targeting `1000E010`.
No direct store to the bank selector or those sample addresses was confirmed.
Computed pointers, callbacks and bulk writes remain possible. The startup
zero-fill covers both banks. A runtime write trace after zero-fill is needed
to tell whether they are populated on this build.

## Timing

`0025F960` subtracts the previous Count sample at `007487B0` from CP0
register 9, converts the unsigned delta to float, and multiplies by
`0x31690453` (approximately 1/294912000 seconds). It initially writes the
result to `004F7E28` and `004F7E24`, refreshes the sample, and applies
conditional adjustments. `004F7E24` can be overwritten later in the function.
The conditional path at `00236C9C` passes this value in `f12` to `00118000`.

Separately, `00236594` and `00236914` bracket part of the update with Count
reads. The same scale converts the difference to seconds stored at context
`+14`. This measures work within the update. The [live Phase 2 timing
trace](GAME_LOOP.md#live-frame-timing--phase-2) separately counted two
NTSC fields per outer update in the sampled gameplay scene.

## Application dispatch

`00501708` points to `00237108`, which calls `002370B0(1, 0xFFFF)`.
That initializer installs `00505430` at `00747E80`. Slots `+0C`, `+10`,
`+14` contain `00236568`, `00236A38`, `00236B28` respectively. Assuming
the installed table is still active, the conditional `jalr` at `00236A04`
selects `00236A38`. Its calls and clearing of context `+2C`, `+18`, `+2E`
suggest a reset or transition. Runtime dispatch has not been observed.

The conditional call to `00182718` walks linked objects and invokes slot
`+0C` for enabled nodes. `00236B58` contains a separate timed path through
`00118000`, `00150388`, `00314358` and `0012AF70`. These are candidates
for gameplay tracing; their specific roles remain unverified.
