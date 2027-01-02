# Stage 2: startup to the outer application loop

Addresses are EE virtual addresses in the local USA image. The names below
describe observed roles; original symbols are unavailable. Run
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/trace_game_loop.ps1`
to check 90 static calls, regenerate local listings, and test the loop and
controller packet handling. See `UPDATE_PATH.md` for the subsystem trace.

**Integration status: Partial.** The outer-loop address and its sampled live
cadence are recovered, and isolated instruction tests exercise its control flow.
The repository now has a bounded partial EE CPU and synthetic syscall-60/61
coverage, but it has not been demonstrated from ELF entry through this loop.
Later R5900/platform services remain missing, and the Android loader path still
stops at syscall 60 without invoking that CPU. No loop iteration has been
produced by the Android port. See [`EE_RUNTIME.md`](EE_RUNTIME.md) for the
execution limits and unsupported instruction/service boundary.

## Startup path (static)

| Call site | Target | Evidence |
|---|---|---|
| `001001A4` | `003D0708` | Eight direct initialization calls, then tail jump to `003D1970`. |
| `001001AC` | `003CB4A0` | Syscall 100 with `a0=0`, followed on return by `ei`. |
| `001001E4` | `00199218` | Saves two arguments, clears 16 KiB scratchpad. The subsequent bounds check compares `0x278` against `0x4001`, taking the path past a spin loop. |
| `00199294` | `00100250` | Sets up a stack object, calls `001991F0`, `002185E0`, `00218768`, then passes arguments to `0025CF70` and `0025A070`. |
| `001002D8` | `001991D0` | Wrapper calls `00100308` at `001991D8`, then returns to cleanup in `00100250`. |
| `001005A8` | `001014D0` | One-time setup after option handling in `00100308`. |
| `001005C8` | `001018A0` | Repeated update, with a single direct call site found in the image. |
| `001005DC` | `00101958` | Shutdown sequence, then `00100308` returns zero. |

## Loop and exit condition

`001004D4` sets `s1=004F0000` in a branch delay slot. Both `001005B8` and
`001005D0` read the same byte at `004F7C7D`, initially zero in the file.
The branch at `001005BC` skips to shutdown if already set. Its delay slot
stores 2 at `004FAB8C` on either path. At `001005D4`, the signed displacement
of -4 words branches back to `001005C8` while the byte is zero.

The update writes 2 to `004FAB8C` again, calls `00236568` with `00747E80`
as context, conditionally calls `00227DA0` if context byte `+2C` is zero,
then calls `00103A50` and `001832B8`. Two more paths test and clear bytes
`004F6D3C` and `004F6D3D`. The live NTSC capture below measures this loop.

Within `00236568`, call `002366C0` reaches `00235EB0`. Two conditional
calls at `002366E0` and `0023671C` reach `00235F00`. These helpers set
the exit byte to 1 at `00235EEC` and `00235F4C` respectively when:

```
index = word[0079E010]
changed = byte[0079E019] XOR byte[0079E119]
selected = byte[0079E019 + 256 * index]
(changed AND selected) != 0
```

This detects newly set bits when the index selects the current sample.
The producer of the two banks and their physical meaning remain unknown.

## Live frame timing — Phase 2

In the sampled USA gameplay scene, **one outer update covered two NTSC
fields (one interlaced frame period) and one graphics submission**.
The unpaused mean was **33.3572 ms per clock increment (29.979 Hz)** in
emulated EE time. This measures the game loop and display interrupt timing.
The trace cannot establish unique pixels, host monitor presentation, Android
timing, or the update frequency of any individual object.

The local PCSX2 2.8.2 capture `analysis/cadence-o2q6yicr` uses `SLUS-20500`,
CRC `E169BAF8`, NTSC, with 48 registered entries and manager `00DCD0B0`.
The VM ran with the limiter off, muted, with private settings and no memory
cards. The measurement uses guest counters throughout.

| Breakpoint | Observation |
|---|---|
| `001005C8` | The outer call to `001018A0`. Its store at `001018B4` requests two intervals at `004FAB8C`. |
| `003B931C` | The VBlank handler has incremented `00762084` and is about to read countdown `007620D0`. Registration at `003BA20C..003BA21C` passes handler `003B9300` and interrupt 2 to syscall 16. |
| `003BA950` | The wait path has reloaded the countdown from `004FAB8C` at `003BA94C`. |
| `003BB278` | The graphics path has returned from `003BB360` and incremented `0079FE40` at `003BB248`. This counts submissions; the display buffer addresses can stay unchanged. |

**Debugger window:** 50 stops at clock values 3570–3579 include ten outer
calls, yielding nine complete call-to-call intervals. Each contained two
VBlank stops (countdown 2, then 1), a reload to 2, and one submission.
Across the ten calls the field counter went from 6541 to 6559 and the
submission counter from 4625 to 4634. The debugger showed `SMODE2=1`
(interlaced). The checker recognizes the highlighted PCs and mode from
the recorded debugger images.

**Unpaused window:** Clock values 3596–3760 were all observed. The field
counter advanced 6591→6919 and submissions 4650→4814 across 164 clock
intervals. Each CP0 Count delta, including the wrap at 3724→3725, agreed
with the raw delta at `004F7E28` within 1 µs. Sampling was asynchronous,
so only the frozen trace establishes event order. Other code also calls
`0025F960`; do not assume every clock increment in menus or loading screens
is an outer update, or force a fixed timestep in the port.

Run `py -3 -B tools/check_loop_cadence.py` with Pillow and the private
capture for offline replay. `tools/trace_game_loop.ps1` includes this check
when the capture is present. Neither command starts an emulator.

## Isolated test boundary

The harness executes the actual loop instructions from `001005A8` through
the return from shutdown, including delay slots. It substitutes immediate
returns for setup and shutdown, and runs only `00235EB0` in place of each
update, preserving the outer return address. With bank index zero, the
pre-set exit flag produced zero ticks, sample `[1]` produced one, and
`[0,0,1]` produced three. All paths invoked shutdown once. These tests
isolate control flow; full startup, real bank writes, and rendering remain
untested.
