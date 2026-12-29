# Stage 2: startup to the outer application loop

Addresses are EE virtual addresses in the local USA image. The names below
describe observed roles; original symbols are unavailable. Run
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/trace_game_loop.ps1`
to check 27 direct calls, regenerate local listings, and test the loop and
controller packet handling. See `UPDATE_PATH.md` for the subsystem trace.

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
`004F6D3C` and `004F6D3D`. One iteration per displayed frame is unverified.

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

## Test boundary

The harness executes the actual loop instructions from `001005A8` through
the return from shutdown, including delay slots. It substitutes immediate
returns for setup and shutdown, and runs only `00235EB0` in place of each
update, preserving the outer return address. With bank index zero, the
pre-set exit flag produced zero ticks, sample `[1]` produced one, and
`[0,0,1]` produced three. All paths invoked shutdown once. These tests
isolate control flow; full startup, real bank writes, and rendering remain
untested.
