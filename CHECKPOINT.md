# Project checkpoint

**Project:** Red Dead Revolver — native Android ARM64 port  
**Checkpoint date:** 2026-12-30  
**Status:** The verified C11 vertical slices now have an Android-facing C ABI, a minimal CMake/NDK shared-library target, and an ISO-free host smoke harness. Deterministic replay and the scene-query vertical slice are verified under emulation. Record placement, gameplay owner linking, activation and the parentless owner update match isolated EE traces with explicit host inputs. The NDK target and physical Android execution remain unverified in this environment; playable startup remains open.

## Phase 6 — collision and pose evidence

`scene-o8ybhq7a` records an accepted triangle at tick 3467. The checked
Windows and emulated ARM64 readers reproduce all nine result words for face
2189. This stop precedes the face-index store and final candidate decision.
The fixture joins grid queries, four consumer lists, local transforms and
one- or two-leaf triangle tests across all 16 masks. The 64 scenarios include
scripted calls. A separate nine-stop replay (`scene-2v0qr7ex`, tick 3465)
connects 25 recorded sources to six mesh calls, three with clipped entry.
Candidate three won with face 2189. All 44 caller bytes matched at return,
as did counter deltas for candidates 2–6. Six corruptions of the final
receiver and a missing root each rejected the query without publishing
the earlier hit. All six segments had equal
world and local coordinates; opaque scratch fields came from the capture.
The sphere proxy and Android ABI remain unchanged.

`scene-qdvpkuio` (tick 3463) independently checks the duplicated winning
face: seven leaves, 14 fresh tests, six duplicates and 44 matching bytes
before post-processing. `geometry_advance_leaf` now lives in the native
core. The multi-leaf loop and sparse-memory query adapter remain fixtures.
The owner-chain comparison checks 1,000 EE copy/inverse/composition sequences
and four rejection cases; frame scheduling remains open. See
`analysis/owner-scheduling-audit.md` for the two holder tables and gates.

The local EE visit loop passed 18 fresh marks and index publications plus
108 duplicate decisions. Thirteen synthetic mesh walks cover ties, late
failure, duplicate hits and misses, repeat cancellation and retained hits
on walker zero. The latter two exits still need direct live confirmation.

`scene-8_uvrzi8` verifies the paired lists using recorded links. The manual
logs have 63 ms median spacing, with 4,109, 4,198 and 8,412 missing counter values.
Their input replays establish cross-target determinism only. Live repeat
and retained-one exits, populated `+40/+50` lists and nonidentity live
transforms remain priorities before enabling runtime collision.

For future `--descriptor-heads` recordings, run
`py -3 -B tools/check_descriptor_heads.py analysis/<capture>/descriptor_heads.jsonl`.
The audit counts mapped heads `02` and `04` for manager categories `+40`
and `+50`. Existing manual captures lack this optional file, so these
categories are unobserved by that recorder.

The user-reported Chapter 3 restart (`manual-w7tvoj7n`, ten minutes)
yielded 9,509 samples, 9,137 valid regular walks and 8,980 pool checks.
All 304,288 bytes of frame statistics matched across Windows and emulated
ARM64 when replaying the sampled masks. At counter 61986 the pad changed
from 64 to zero between samples. Global face acceptance increased by
80,811 across comparable intervals; individual shots and damage cannot be
identified. The recorder samples only the first descriptor head.

At manager `00DCB8B0`, base `00DCE3E0`, key 571 was observed at index 178
(counters 47376–55105) and later 0 (63081–63783); key 573 appeared at 180
(47263–54554) and later 1 (61988–63783). These ranges bound observations
in the change log. They do not establish continuous membership, identity
across reloads or which allocation operation occurred between observations.

## Phase 5 — headless platform separation

`PORT_PLAN.md` item 5: controller packet sizing now has one core implementation,
and the Android wrapper obtains button history from runtime state. Synthetic
dispatch data is private to the fixture. The public ABI parity check matched
Windows and emulated AArch64 across 64 frames, 48 malformed packets and
miss/error/hit queries. Host smoke exercised two interleaved runtime handles.
The ARM fixture uses a test allocator; Android libc and device testing remain open.

## Source

- Local ISO: `Red Dead Revolver (USA).iso`
- Boot executable: `SLUS_205.00`
- The ISO is intentionally not duplicated by this checkpoint.

## Findings

- Valid ISO9660 PS2 image.
- Executable is a 32-bit little-endian MIPS ELF (`e_machine = 8`).
- Entry point: `0x00800008`.
- One loadable segment at virtual address `0x00800000`.
- The visible `.text` is a small startup/loader stub.
- A custom loader/decoder appears to process data embedded after the stub.
- The stub transfers to `0x00100008` inside the recovered image. This is
  runtime startup. The call at `0x001001E4` targets probable `main` at `0x00199218`.
- PS2 platform targets to account for are EE, VU0/VU1, GS, SPU, DMA, I/O,
  controller, timing, and memory-card services.

## Generated files

- `tools/inspect_ps2_iso.ps1`
- `tools/decode_mips_stub.ps1`
- `analysis/SLUS_205.00`
- `analysis/elf-header.json`
- `analysis/program-headers.json`
- `analysis/sections.json`
- `analysis/startup-mips.txt`
- `tools/MipsLoaderEmulator/Program.cs`, `tools/validate_stage2.ps1`
- `analysis/stage2.bin` (raw, base `0x00100000`, length 4,497,384)
- `analysis/stage2-entry.txt`, `analysis/stage2-init.txt`, `analysis/stage2-main-candidate.txt`
- `GAME_LOOP.md`, `tools/trace_game_loop.ps1` and local listings under `analysis/`
- `UPDATE_PATH.md` (controller records, timing, dispatch and exit-bank limitations)
- `NATIVE_UPDATE.md`, `native/update.c`, `native/grid.c`, `native/update.h`
- `tools/validate_grid.ps1` (run through `validate_native.ps1`)
- `native/lifecycle.c`, `tools/validate_records.ps1`, `tools/check_records.py`, `tools/record_test.c`
- `native/grid_internal.h`, `tools/validate_placement.ps1`, `analysis/record-owner-*.txt`
- `analysis/holder-scheduler-audit.txt`, `analysis/pcsx2_manual.py`, `analysis/pcsx2_scene.py`
- `analysis/scene-candidate-2aca90-contract.md`
- `analysis/geometry-symbols.vers`
- `tools/validate_native.ps1`, `tools/validate_derived.ps1`, `tools/update_test.c`, `analysis/update-arm64.o`
- `PORT_PLAN.md`
- `QWEN_REVIEW.md`
- `LOADER_ANALYSIS.md`
- `CMakeLists.txt`, `native/android_api.c`, `native/android_api.h`, `tests/native_api_smoke.c`
- `ANDROID_RUNTIME.md`, `tools/validate_host_smoke.ps1`, `tools/validate_android_arm64.ps1`, `tools/validate_android_api.ps1`

## Resume commands

From `C:\Users\Zach\Documents\Random`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\inspect_ps2_iso.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\decode_mips_stub.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_stage2.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\trace_game_loop.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_native.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_runtime.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_host_smoke.ps1 -Zig C:\path\to\zig.exe
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_android_arm64.ps1 -Ndk C:\path\to\android-ndk
py -3 -B analysis/test_pcsx2_scene.py -v
py -3 -B analysis/check_pcsx2_scene.py analysis/manual-c5uh9w9f analysis/scene-8hv8j2p5
```

With `analysis/stage2.bin` present, `validate_native.ps1` runs the loop and pad
tests too. It uses Zig 0.14.1 from the OpenCode temporary directory. If that
cache has been cleared, supply `-Zig C:\path\to\zig.exe`. The host executes
the C tests. The script builds `analysis/update-arm64.o` and links
`analysis/libupdate-check.so` with undefined symbols rejected. It checks
both ELF headers. Android execution remains unverified.

## Latest verified milestone

`geometry_indexed_face` now covers `001A2720` triangle selection, the
conditional ABC to ACD retry and local result calculation. Windows and
emulated ARM64 matched 14 isolated MIPS cases with `0014D6E0` scripted.
Five invalid cases failed closed and an unused fourth index was ignored.
`native/vector.c` now recovers `0014D6E0` and the `0014D8C0` two-triangle
sibling as separate bounded APIs. `tools/validate_vector.ps1` passes 1,500
EE-reference cases on Windows and emulated ARM64. The `001A2720` listing proves
face `+10/+12/+14` map to B/E/F and `+16` supplies G for the B/F/G retry;
an asymmetric end-to-end fixture exercises the connected vector adapter.
The `002ACA90` note now records the proven root bounds, child address rule,
face address formation and slab-guided traversal boundary. At the `001A2720`
call site, the face index forms the face address; inside that helper `s2` is
the local-segment pointer. Runtime wiring remains open. `geometry_segment_box`
covers the generic slab calculation. Initializer `002B2178` and all 18 words
at `0074F428` in `scene-twsng4ji` establish the six axis directions.
The slab helper's reciprocal-then-multiply
arithmetic matches the local `002B1760` sequence. `tools/check_segment_box.py`
differentially executes the local words against the helper for 161 cases
(68 entries). `geometry_outside_entry` exposes the entering-plane direction
separately without claiming the unresolved scratch block. Targeted local-ISO stops at `002B1D88` and `002ACE8C` now confirm
the delta/reciprocal/current-point argument blocks and one nonzero child-pointer
return. The static caller listing resolves the branch policy: some paths force
the candidate to zero, current/previous-node repeats return zero, a zero
candidate otherwise returns the retained result flag, and other nonzero
candidates loop. `scene-j01_kg3j` and `scene-f9m53dcf` now confirm zero
walker and endpoint shortcut exits respectively, both with retained zero.
`scene-oidawej3` confirms an accepted leaf/point returned one. Repeat and
retained-one-on-zero outcomes remain synthetic. The traversal helper
remains outside runtime collision. `tools/validate_geometry.ps1`
compares the test-only C `probe_traversal` against 750 synthetic MIPS cases
on Windows and emulated ARM64 (502 selected leaves, 248 outside). The
10 joined iterations also match Windows and emulated ARM64 with budget
checks; 12 isolated caller fixtures are MIPS-only. Both saved
traversal stack windows are checked separately. A new paired capture,
`analysis/scene-__ek4dfd`, matched live `v0=011BDF8C` at tick 6000 against
offline EE, Windows and emulated ARM64 using six captured rows. The caller
continuation is predicted from the return stop; no final collision is inferred.
The `002ACA90` leaf scan is now exposed separately as checked
`geometry_leaf_entries`: node `+1C` points to a table with six bounds, count
`+18`, and packed indices `+1A+2*i`. It is fixture-tested on Windows and
emulated ARM64, with explicit host caps, and remains disconnected from
runtime collision. The accepted-face capture `analysis/scene-lnmoaziq` now
confirms one runtime table: count 6, indices 2189 through 2194, and decoded
bounds. Dedicated fixtures cover caller-capacity rejection, the internal
4096-entry cap, atomic output on a mid-list read failure, and overlapping output
span rejection. The endpoint gate now matches 652 local MIPS fixtures,
including disjoint slab intervals that still permit scanning. Runtime
empty/miss/fallback cases remain uncaptured.

`00472A70`/`004729D8` publication now copies point, vector, fraction, scalar
and status fields before writing the published object word last. The scene
fixture verifies the output words and partial-store failure behavior.

The `002BD528` listing has been mapped independently of the triangle work.
It has four mask categories: record heads `+0/+6`, manager arrays `+44`,
`+54` and `+20`, predicate slot `+108`, and category post-filter slots
`+A8/+AC/+B0/+B4`. Phase 6 verified the `+11C` descriptor remap, all
327,675 aligned source index cases and 99 synthetic EE loop cases. A live
sample confirmed six slots and a nonidentity mapping. The loop fixture stubs
two geometry calls. Separately, `probe_candidate` combines `transform_point`
with the recovered closed segment/sphere test. It passed 527 bounded integer
cases, 64 EE mask cases and 17 gate/error cases. Live predicate acceptance
and rejection matched. The `+20` host stage now dispatches `+B4`. All four
live output capacities matched the 128-index constructor default.
`scene-5up5fbkk` replayed 17 sources through the test-only predicate and
host walk on Windows and emulated ARM64. Only the `+1C` list was populated:
154,155,164; total 3 and flag 1 matched. Sixteen EE consumer cases and seven
atomic failure checks passed. The joined fixture checks source pool bounds
and evaluates predicates while walking. `scene-ow37233x` (return only)
reproduced `+30=[183]` and six `+1C` entries. `scene-abwt5i__` paired both
endpoints, five mapped rows, 35 sources and four accepted indices on Windows
and emulated ARM64. All 82 selectable rows lacked `+44/+54` heads at that
stop. Seek populated `+40/+50` in another scene or manager state. The map
producer passed 260 EE differentials; list tests cover 75 groups and reject
76 atomically. The synthetic runtime walk remains unchanged. See
`analysis/scene-broadphase-2bd528.md`.

The independent owner-pose helper is now bounded: `00147730`/`001477C8`
accept four XYZ groups, transpose the first three basis groups and compute
`-R^T*t` for the fourth. `native/pose.c` and `tools/validate_pose.ps1` cover
aliasing, malformed floats and ARM64 compilation. `owner_pose_compose`
matches 1,000 in-place integer products from the `00144850` interpreter.
Activation still accepts a host-supplied pose.

## Placement and owner milestone

`place_record`, `setup_record_owner` and `restore_owner_record` preserve
the allocated record and its key. A valid key reaches group 1 with either
definition flag. Only the set flag rebinds the current holder. The object
predicate tests a nonzero marker or an unexpired unsigned timestamp.
Secondary parking is rejected because the isolated EE sequence leaves
stale primary membership on restoration.

The `0x380`-byte gameplay entry's `+8C` array now connects to the record
owner. `link_entry_owner` resolves a name and constructs the callback.
`activate_entry_owner` follows `00454318` through preparation, enable,
activation and two grid restorations. `activate_record_owner` also covers
the non-null block reset at `00191520`. `update_record_owner` publishes
the pose and handles the parentless queue path. `record_owner_motion`
reports the service selected by `owner+168` and stops before execution.
See `NATIVE_UPDATE.md` for bounds and host-supplied allocations and poses.
The combined link/activation/update test uses a synthetic call order.

The native suite checks 90 direct calls and compares 34 successful
placement/owner cases on Windows and emulated ARM64. The secondary parking
guard and 68 malformed cases rejected without writes. The offline scene
tests and both saved capture checks pass. Nine additional owner breakpoints
in the local CSV are disabled; the sole enabled stop remains `002B7030`.

## Earlier record milestones

`release_record` and `register_holder` cover bounded tag 1/5 recycling and
external holder registration. Windows and emulated ARM64 matched 14 isolated
EE cases, including five re-registrations and two immediate record takes.
The empty pool and 39 invalid inputs are checked separately.

`update_holder_entry` now follows one real caller from `0046E9F8` through
the branch to `0046EBA4`. A definition flag selects a pose-only update or a
manager `+34` release followed by bodyless binding and `+20` registration.
Seven replacements and one pose-only update matched the EE with only the
fresh allocation supplied within the iteration. Thirty malformed inputs
and two original infinite-loop cases failed closed. See `NATIVE_UPDATE.md`
for storage, lookup and commit restrictions. The 640-frame synthetic replay
still matches all 48,912 output bytes on emulated ARM64.

This sequence can produce the observed group 33 to 43 change at index 181
in `manual-c5uh9w9f`. Its execution in that session remains unverified.
The next targeted isolated stops are `0046EB1C/2C/78/84` for replacement
and `002B7030` for scheduling. The read-only manual sampler can now record
regular keys, two pool heads, object state and possible owner links. These
new fields have offline tests only. No new gameplay session was started.

## Scene-query milestone

`scene_query` now separates candidate enumeration, object-frame conversion,
nearest acceptance, publication and the final published-word result. The
runtime enumerates manager list membership with bounded links rather than
scanning free/parked records, reloads the output limit for each candidate and
fails closed on malformed guest paths. Its narrow phase remains the validated
sphere proxy, with unresolved services represented by explicit host hooks.

The manager reset offsets are `+4E/+3E/+2C/+18` (hex). The synthetic
walk skips groups 0 and 1 and rejects duplicate links. The runtime suite
includes 27 host checks and 61 MIPS comparisons on both Windows and
emulated ARM64, using identical starting memory and scripted services.

`validate_native.ps1`, `validate_runtime.ps1` and
`py -3 -B analysis/test_pcsx2_scene.py -v` pass after integration. The replay
still matches all 48,912 bytes on emulated ARM64. This milestone does not claim
exact triangle collision or impact/effect semantics.

## Next milestone

The outer loop
at `0x001005C8` calls `0x001018A0` until byte `0x004F7C7D` becomes nonzero.
See `GAME_LOOP.md` and `UPDATE_PATH.md`. The installed table resolves
`0x00236A04` to `0x00236A38`. See `NATIVE_UPDATE.md` for the callback
walk and probable UI path. `0x004C50EC` resolves to `0x002B2F48` for the
observed initializer. The record walker now has a tested spatial grid path
and a transform snapshot callback. The separate holder method forwards the
delta to `0x003EDD08`. Slot `+0x24` (`0x003EDE40`) now runs both integration
branches, including rotation. `0x00283E28` now computes the packed transform.
The host matched 12 grid, one direct transform and 19 timed body fixtures.
Periodic maintenance `0x003ED778` and the alternative solver `0x003EE3E0`
now execute on both sides, including the seed update and singular systems.
`step_derived_pre_service` now matches one inactive and sixteen derived
linear/angular count fixtures through the first unresolved service boundary.
The scheduler investigation distinguishes the holder method `002B7030` from
the larger per-entry gameplay update `004566D8`, called by `00458AC8` in a
`0x380`-byte entry loop. The explicit native holder loop remains unchanged
until the original dynamic caller and membership are recovered. The
`0046E940` construction path binds a holder and calls manager slot `+20`
(`002B3110` -> `002BB738`) to allocate/link a manager-owned `0x2C0` record;
the separate `0046D650` path can rebind the existing holder and calls
manager slot `+40` (`002B3150`) for group-one placement. Neither decoded path proves child-tree membership
or frame scheduling, and no direct `jal 002B7030` was found.
The factory at `002516B8` selects type-3 constructor `0024FE68` or type-4
constructor `002505F0`; their installed tables (`00505EE0` and `00505E98`)
and the base table (`00505F70`) all resolve slot `+0C` to `0024EF40` at the
`00458AA8` entry-object dispatch. This is a common gameplay-entry callback,
not the holder `002B7030` scheduler.
The `004589F8` entry loop bypasses the callback and all four following
calls when the auxiliary pointer is present, its `+0x0C` child is missing
or has byte `+0x264` clear, and the float at `*(aux+0x18)+0x10` fails
the `<= 0` test. Otherwise the known tables call `0024EF40`, then run
`004579C0` conditionally, followed by `004566D8`, `004575C8` and
`00458688`. This is entry-object frame-order evidence, not holder
activation/scheduling evidence.
The four derived helper services now have checked APIs and MIPS/native
fixtures. The rotation fixture was corrected to pass a single-precision
delta rather than an integer zero.
The former empty movement query is now the bounded scene-query pipeline above,
using the proven transformed center and radius as a narrow-phase proxy. It
fails closed for unknown geometry/effects and has a dedicated hit/miss fixture.
Next recover the pose operations `00147730`/`00144850`, motion services
`00191008`/`00190A28`, and callback `0046DA00`. Check the live registry
`+48` dispatch and timing of owner activation, pose publication and grid
walking independently of the holder scheduler. Keep the synthetic schedule.
Automated PCSX2 runs reached Chapter 1; see `analysis/pcsx2-chapter1.md`.
Direct breakpoints at holder `002B7030`, body slot `002B7234`, and body
slot `002B7274` produced no secondary stop through the documented Chapter 1
input runs. This is negative evidence for the observed holder population,
not a global scheduler result.
The player reported reaching Chapter 2 in the manual session. Capture
`manual-c5uh9w9f` shows a manager change and three embedded bodies in one
sample. The chapter boundary was not timestamped. See
`analysis/holder-scheduler-audit.txt` for the observed layout and next
breakpoint targets. No execution of the holder scheduler was verified.
Only the startup zero-fill has been observed writing the watched exit
selector; later producers remain unresolved. Native startup remains open.
Keep analysis local; graphics and full Android application packaging remain
deferred. The headless C ABI/NDK build foundation is documented in
`ANDROID_RUNTIME.md`; the NDK/device path still needs execution on a configured
Android toolchain/device.

## Qwen status

Qwen reconnaissance completed once. Its verified findings are recorded in
`QWEN_REVIEW.md`. A follow-up verification pass was stopped on request; no
unsaved result from that pass should be considered part of the project.
