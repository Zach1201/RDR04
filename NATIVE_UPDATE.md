# First native update routines

`native/update.c`, `native/grid.c` and `native/simulation.c` expose checked C11 entry points from the EE update path.
`tools/validate_native.ps1` builds the same source for the Windows host and
Android AArch64. It compares the host output to isolated MIPS instruction
traces, and verifies the target object is little-endian ELF64, type `ET_REL`,
machine 183. It also links `analysis/libupdate-check.so` with `--no-undefined`
and checks its `ET_DYN` header. Android execution and full game startup remain untested.

## Object traversal

The call at `00236700` conditionally enters `00182718` on the context at
`00747E80`. The initial `0017F5E0` call returns immediately. The walk reads
the first child at owner `+10`. A child has a method table at `+00`, parent
at `+04`, sibling at `+08` and enable byte at `+0C` (hex offsets).
`001827C8` appends children. `00182744` saves the sibling before `00182750`
dispatches table slot `+0C`, passing the child as `a0`.

- `002363F4` attaches `00747EB0`. The initializer at `00237128` installs
  table `00505458`, whose `+0C` points back to `00182718`. Nested traversal
  is therefore possible.
- `00228690` appends objects to `0079F178`, count `0079F170`. The loops at
  `0022C888` and `0022D1FC` attach entries to `00747E80`.
- The registration at `00228F54` uses table `00505040`. Its `+0C` callback
  `004C50D0` delegates through object `+1C`, table `+84`, slot `+0C`, then
  calls `00150388`. The object constructed at `00249D18` and registered at
  `00229A08` has table `00505C40`; its `+0C` method `0024A0D0` returns
  immediately. Actual membership and activation order depend on game state.

`update_children` keeps guest addresses as 32-bit values. The host supplies
checked memory reads and a dispatch function that resolves known guest
targets. The host must enforce a reasonable shared traversal budget across
recursive calls. Cycles, unmapped reads and unknown callbacks should fail
closed. No guest address is cast to a host function pointer.

## Timing and UI

`finish_clock` covers `0025FBAC` through `0025FC14`. It increments the
32-bit counter at `004F7E0C`, clamps the selected delta at `004F7DF0` to
the limits at `004F7E08` and `004F7E04` (initially 0.0001 and 0.1 seconds),
then writes its reciprocal to `004F7DF8`. It accepts finite values and valid
positive bounds. Earlier clock selection, overrides and scaling are outside
this function. The initial `1/60` value at `004F7E00` alone cannot establish
a fixed simulation rate.

`00118000` appears to update UI screens. Evidence includes menu and screen
identifiers around `00515900`, the reverse pass over pending requests at
object `+374`, and a forward pass over enabled objects (`+39`) using table
`+448`, slot `+10`. The `001180F0` call forwards the incoming delta in its
delay slot. Example tables `00502B10`, `005033A8` and `00502BB0` select
`00125218`, `004C04D0` and `001046B0`. Callers at `00236738` and `00236794`
select different delta fields (`004F7DF0` and `004F7E24`). Preserve those
separately. The main gameplay simulation method remains unidentified.

## Validation scope

The synthetic tree uses five nodes and real table entries from the local
image. Both host and interpreter enter a nested list, skip a disabled node,
and visit three leaves in the same order even when a leaf clears its sibling
link. Leaf behavior is simulated. Additional host checks cover an empty list,
a cycle and an unmapped table. Six clock inputs cover negative, zero, both
limits, an interior value and a value above the maximum. All six matched
the interpreter's output bits for delta and reciprocal with counter wrap.
The interpreter uses host floating point; EE-specific rounding has not been
verified against hardware.

## Registered object, record lists and queue

The setup at `00228EF0` installs table `005071C8` at manager offset `+84`.
The wrapper stores that manager at `+1C` and is registered at `00228F54`.
`update_registered` follows the same indirection as `004C50D0`: the call at
`004C50EC` uses the manager's slot `+0C`, which holds `002B2F48` in this
table. The host resolves this address to `update_records`. Other tables can
select different routines.

`update_records` starts at group 2. Manager `+DC` holds a 16-bit count;
`+E0` points to 10-byte group headers. Each first halfword indexes a record
of size `0x2C0` relative to the pointer at manager `+34`. `FFFF` ends a list.
The next index is captured before invoking optional slot `+38` on the object
reached through record `+14` and its holder's first word. The method receives
the record as its second argument. Every visited record then goes through
`002BC400`. The final call through `002B9070` leads to a no-op in this build.

After dispatch, `00150388` passes the wrapper's `+14` index and `+18` float
to `00151540` (`queue_update`). The allocation at `001512E8` receives 36
groups on the observed startup path. The count and base are `0079EEA4` and
`0079EEA8`. Each `0x654`-byte bucket has a count at `+04` and up to 200
eight-byte entries at `+08` (float bits, guest object address). A full bucket
ignores the submission. The native implementation also rejects invalid group
indices. Guest writes are sequential; a host store failure can leave partial
entry data without incrementing the count.

The additional differential tests execute the wrapper, record walk and
submission instructions using synthetic records. They hook the optional
method and `002BC400`. The optional method changes the current link to test
saved-next behavior. Empty groups, null holders, null objects and bucket
counts 0, 199 and 200 are covered. The C harness also rejects a cyclic
record list by budget and an out-of-range group. The fixtures exercise the
walker only; real `002BC400` expects valid holder/object pointers on its
lookup path.

## Spatial grid and timed object methods

`update_record` translates `002BC400`. The lookup through `002B86E0` and
`002B8628` reaches manager slot `+134` (`002B84A0` for table `005071C8`).
The direct position is object `+34` and `+3C` (X/Z). With an attached shape,
`transform_point` (`00283E28`) starts with the translation at matrix `+24`
and accumulates three packed basis vectors scaled by the shape point at
`+20`. The point can be word-aligned without being quadword-aligned.
Shape `+38` expands the inclusion bounds.
Outside the bounds the selector returns 1. Inside, it returns
`3 + xCell * (zMaxIndex - zMinIndex + 1) + zCell`. Coordinates within
the original bounds use floor of the displacement times manager `+D4`.

If record `+10` differs, `002BA3E0` unlinks the record, then `002BA4D8`
recomputes the destination and inserts it. Manager slot `+120` resolves to
`004C2178` (10-byte headers). Regular and secondary heads use offsets 0
and 6. The code updates adjacent links, counters, lookup arrays, a list and
a membership bitmap. This is specialized to valid mapped records and the
observed method targets. Writes are incremental; discard a failed fixture.

### Bounded movement query

The motion path at `00468B18` passes manager `+84` target `+E4` to
`002BF168`. That method clears query state, enumerates manager-owned record
lists and then calls per-candidate virtual geometry methods. The exact
candidate geometry/effect callback remains unresolved, so the native runtime
does not call guest addresses or claim full collision equivalence.

`native/geometry.c` now exposes the recovered scene-query vertical slice:
`scene_query` keeps list enumeration, object-frame conversion, per-candidate
limit reload, narrow-phase acceptance, publication and final published-word
result separate. With no scene binding, `native/runtime.c` supplies a cycle-bounded membership walk
over the manager heads, checked host hooks for the unresolved services and the
existing sphere proxy as the object-frame narrow phase. It returns the nearest
published hit, zero for a bounded miss, and -1 for an unmapped, malformed or
budget-exhausted path. The proxy leaves the impact hook null. `validate_native.ps1` and
`validate_runtime.ps1` now compile and link this path for Windows and Android
AArch64; the query fixture covers hit, miss, nearest-point output and
invalid-target rejection.

`002B82D8` clears halfwords at offsets `+4E`, `+3E`, `+2C`, `+18` in that
order. The disassembler prints the offsets in decimal. The fixture checks
all 128 surrounding bytes. The synthetic runtime walks groups 2 through 11,
checks both heads and rejects repeated indices with a 64-bit membership
bitmap. Group exclusion is a host policy pending recovery of `002BD528`.
Direct callers supply `rt.budget`; initialization sets it to zero. Discard
query scratch on error, including failures after a partial publication.

`geometry_broadphase` now exposes a separate host-only boundary for the
recovered `002BD528` ordering. It processes record heads `+0` and `+6`, then
manager-array sources `+44`, `+54`, and `+20`, applying the predicate before
the category post-filter. Explicit callbacks own source decoding and
quantized-index calculation. The synthetic adapter consumes the record-head
(`+0/+6`) stage. `native/scene.c` adds a read-only adapter for `+0/+6` and
`+20` sources. Only explicitly bound core instances use it. It rejects
selected populated `+44/+54` heads and unconfirmed mesh exits.

`validate_geometry.ps1` also runs offline EE checks for all five aligned
source-index calculations and 99 loop cases from `002BD528`. These cover
the `+11C` remap, `+108` exclusion and bit masks, four append routines and
manager `+06/+10` publication. The loop test simulates `00283E28` and `002842F0`.
Separately, test-only `probe_candidate` uses `native/grid.c`'s transform and
the recovered inclusive segment/sphere comparisons. `tools/check_candidate.py`
compares 527 cases with local `002842F0` words and exact integer distances,
plus 64 EE mask and 17 gate/error checks. The C fixture requires a 16-byte aligned object
for matrix loads. Its float32 checks do not cover all EE accumulator behavior.
Live predicate acceptance and rejection matched. `tools/check_broadphase_lists.py`
also replays one complete captured enumeration using separately evaluated
predicate decisions and test-only staged lists. All four lists matched, with
three indices in `+1C`. `geometry_broadphase` uses slot `+B4` for that list.
Sixteen additional EE cases verify consumption order 1,2,4,8 by mask bit.
`probe_groups` reproduces `002C0330` with signed bounds and at most 75 rows
including row 2. `probe_joined` checks source addresses, indices and links
against per-pool capacities and evaluates each decoded candidate in the
walk. Both probes are test-only. The paired `scene-abwt5i__` replay matched
five grid rows, 35 source inputs and four accepted `+1C` indices. A separate
return snapshot reproduced one `+30` and six `+1C` entries. Populated live
`+40/+50` lists and full runtime integration remain open; only the proven
record-head stage is connected to the synthetic enumerator.
See `analysis/scene-broadphase-2bd528.md` for table-specific evidence.

The additive host-only helpers `geometry_box_contains` and
`geometry_next_child` expose the recovered containment and slab exit
boundaries without selecting a runtime child or changing `scene_query`.
`scripts/check_scene_captures.py` validates the copied traversal captures;
`tools/validate_scene_broadphase.ps1` runs that evidence check alongside the
existing broadphase loop, index and capture checks. The exported Z.ai C
differential fixture remains archived under `2Zai_Stuff/` because its older
callback ABI and leaf-capacity contract are incompatible with this checkout.

`00472A70`/`004729D8` publication is now translated separately: the accepted
point is copied to output `+04..+0C`, the vector to `+10..+18`, the fraction
to `+1C`, the scalar to `+20`, and the status word to `+28`; the object word
at `+00` is written last. Output `+24` and `+26` remain caller-owned halfword
fields. A failed result copy does not notify the manager or report a hit.

`validate_runtime.ps1` includes `validate_scene_query.ps1`. The latter runs
27 Windows checks and compares 61 scenarios to `analysis/query.txt` on
Windows and emulated Android ARM64. Both builds receive the pre-execution
memory image. The comparison covers local segment bits, candidate limits,
notifications, output words and status with scripted services.

### Indexed faces

`geometry_indexed_face` translates the face dispatch at `001A2720`. The
caller at `002ACDA0..002ACDC8` uses receiver `+6C` for 32-byte faces
and `+68` for packed 12-byte vertices. Supply one face address, a stable
vertex array and a host count. Halfwords `+10/+12/+14` select ABC. Only
observed rejection codes 5, 9 and 10 permit a retry with ACD, and only
when `+16` is nonzero. Unknown codes fail closed. `geometry_face_result`
checks the selected fraction against the limit, including equality, and
computes the local result. The caller retains responsibility for `+24`.

At the call site, the face address is formed as `receiver+6C + (index<<5)`;
the vertex base (`receiver+68`) and local-segment pointer are passed unchanged.
Within `001A2720`, `s2` is the local-segment pointer, not an index register.

The geometry suite executes the instruction stream from `001A2720` to
`001A291C` or `001A2958` with scripted `0014D6E0` returns. Fourteen cases
compare vertex order and result bytes on both builds. Five malformed cases
and an unused fourth index are checked separately. The vector intersection
 is now available as a separate checked boundary; the runtime continues to use
 its sphere proxy.

`geometry_segment_triangle` remains a generic checked host segment/triangle
kernel with a separate zero/hit convention. It is intentionally not wired into
`runtime_narrow`; the recovered vector routine is the only candidate for later
integration, pending receiver mesh layout, exact EE saturation/rounding and
caller effect/publication side effects from local ISO traces.

`geometry_segment_box` is a separate checked slab helper for the proven
segment-versus-box portion of `002B1760`. It returns entry/exit fractions and
the clipped entry point. `geometry_outside_entry` also supplies the entering
plane direction from the six-axis mapping initialized by `002B2178`.
Its nonzero-axis arithmetic follows the listing's `div.s 1/delta` followed by
`mul.s` sequence rather than using a direct divide. `tools/check_segment_box.py`
executes the local `002B1760` words and compares status plus the `a2` clipped
point against this helper over 161 deterministic cases; 68 produce entries.
The host `geometry_segment_box` retains ordinary float arithmetic. For
`geometry_outside_entry`, a finite scalar model aligns the smaller add/sub
operand with one guard bit, truncates sums and products toward zero and uses
the host single-precision reciprocal. The instruction checker tests both
models separately. This does not establish general EE floating-point parity.

`scene-vkdhcpa1` and `scene-eh7dhrq1` pair the slab return at `002ACBB4`
with the biased descent return at `002ACC44` for receiver `01164930`.
The original host implementation picked the correct leaf at tick 3464 but
missed Y and Z in the clipped origin. Both new pairs now reproduce all six
point/direction words and return `0116D500` and `0116A2C8`, respectively.
The selector uses half the bias; the walker retains the unbiased origin.
The fixtures check exact descent cost and rejection one unit short.

`geometry_leaf_entries` is a separate host-only `002ACA90` boundary. It
decodes the recovered node `+1C` leaf-table pointer, six bounds floats,
the halfword count at table `+18`, and packed face indices at `+1A+2*i`.
It skips absent and zero-count tables before reading bounds. The endpoint
envelope test at `002ACCC0..002ACD34` treats touching as overlap and does
not require a shared slab interval. The host caps enumeration at 4096 entries
and returns `-1` for
malformed records. It is tested on Windows and emulated ARM64 for overlap,
touching, miss, non-leaf, empty and caller-capacity rejection cases, but is
not wired into the runtime query. Dedicated fixtures reject count 4097 with
capacity 4097, separately covering the internal 4096-entry cap, and simulate a
mid-list bus read failure to verify indices/count are published only after all
indices are decoded; exact and partial overlap between output spans are rejected.
A new accepted-face capture at `002ACDDC` supplies one
runtime table: count `6`, indices `2189..2194`, and decoded bounds are
recorded in `analysis/scene-leaf-table-lnmoaziq.md`.

### Recovered vector intersection

`native/vector.c` translates the instruction-level `0014D6E0` segment/triangle
routine and its `0014D8C0` two-triangle sibling. The first returns the observed
codes `0`, `1`, `2`, `3`, `5`, `9` and `10`; the sibling adds the observed
second-triangle codes `4`, `6`, `7` and `8`. It preserves output values on
rejection and fails closed on malformed pointers or non-finite host
intermediates.

`tools/validate_vector.ps1` compares 1,500 local-ISO-derived fixtures against
the recovered EE reference on Windows and emulated ARM64; all cases pass.
The host deliberately rejects overflow rather than claiming the EE's
saturation behavior. The listing proves face `+10/+12/+14` are the first B/E/F
triangle and `+16` is the optional G used by the B/F/G retry.
`geometry_indexed_face_vector` connects only this proven selector/triangle
boundary; `002ACA90` remains separate.

`tools/check_impact_dispatch.py` checks the query tail and `004728C0`.
The 2026-12-31 nested evidence adds 216 direct capsule-side cases (108 hits,
four atomic rejections), a 19-child miss replay and a 19-child replay whose
third child wins. `scene-ins09h_k` tick 3802 and `scene-jvad8xv6` tick 3599
verified 0021A980 dispatch, 002B4800 child traversal, 0021A9C8 resume, result
and 44-byte publication behavior. `scene-vagr4ft9` tick 3546,
`scene-euo54vu1` tick 3797 and `scene-ofruupi1` tick 3800 supplied the live
paired/dispatch fixtures. The implementation keeps the sphere proxy and
synthetic runtime unchanged; no gameplay damage/effect is inferred.

The serial Phase 6 aggregate passed with exit 0, including 31 offline tests.
The separate headless run passed 5 checks with 0 failures and explicitly skipped
CMake/CTest (CMake absent) and Android NDK/device validation (NDK unavailable).
`analysis/pcsx2_scene.py` provides `--pair-consumer` at 0031A814/0031A898.
The live private Chapter 1 capture `analysis/scene-q25z68gh` reached both PCs.
`tools/check_pair_consumer.py` executes the local instructions through `0031A894`.
At query return the previous sample has already been subtracted. The code
stores `1-hit` in the selected byte, adds it to the channel total, scales by
`0x3DE38E39` and limits the float change using the selected rate and delta.
The geometry suite compares `scene_consume_result` on Windows and emulated
ARM64 against all 136 recorded bytes and 216 generated cases. This caller is
separate from array-motion impacts.

For stage-2 table `005071C8`, `+110` selects grid mapping at `002C0330`,
`+10C` returns immediately (`004C2170`) and `+B8` clears manager byte `+10`
in the return delay slot (`004BEEE0`). Synthetic overrides separately test
output replacement and table reload. Gameplay impact services remain open.
The local `002B1D88` listing confirms slab-guided child selection and the
argument blocks are mapped, while `002B1760`'s `a2` clipped-entry and `a3`
direction outputs are established on its successful path. `scene-twsng4ji`
confirms all 18 direction words at `0074F428`. The last three candidates
in `scene-2v0qr7ex` exercise clipped entry in a complete query replay.

`geometry_mesh_face` follows receiver `+68/+6C` with host-supplied extents.
The indexed adapter uses the second plane distance and models truncation
toward zero for plane distances, division and point interpolation. The raw
vector API retains its original two outputs. Exact live result coverage
centers on face 2189, including `scene-o8ybhq7a`. Native `geometry_walk_mesh`
shares a node/entry budget, tracks previously tested faces across leaves
and commits only the final hit. It accepts inside or clipped starts, at most 128 entries
per leaf and a budget of at most 4096. These are host limits.
`geometry_query_receiver` checks the slot `+58` target, the aligned vertex
span, the 32-byte face span and the bias before calling that walk. These
checks assume stable, read-only guest data for the duration of a call.
`scene_resolve` connects these checks to scheduled motion and direct queries.
It stages the four lists and narrows the hit limit after each acceptance.
The host supplies the opaque mesh bytes `+26`, `+29`, `+2A` and `+2B`.
For `0021A980`, the captured unmasked `002B4800` layout supports centered
capsule children, bounded to 64. Each child consumes shared budget. Its
winning pose is applied before the final object transform. The diagnostic
bridge tests this with a generated record head and the two recorded receiver
inputs. No manager or receiver side effects are written into the snapshot.

`ClockOverride` models the one-shot `0025FA54` gate before `finish_clock`.
The caller supplies the scaled delta, accumulated time, busy flag, nominal
delta and rate. A clear flag uses the ordinary host delta. A consumed flag
publishes the selected value before clamping.

`runtime_tick_scheduled` replaces only the holder pass. Supply arena addresses,
zero-based ordinals, the published frame and the post-clamp delta bits.
`replay_physics` checks the clock, bindings, targets and budget before dispatch
and rechecks later bindings after callbacks. Repeats are explicit. A zero
count skips the pass; a null schedule retains the synthetic order. Neither
the child walk nor grid membership establishes the live schedule.

`tools/capture_body_state.py` uses the private PCSX2 helpers and the reviewed
2.8.2 Windows debugger layout. It checks stopped, repeated reads before the
first body store (`003ED3DC`) and after restoring `ra` (`003ED454`). It
rejects unrecognized register panes. The prior `+1AC` word can contain reused
storage. `tools/check_body_state.py` replays entry words through the native
code, reports per-offset differences and rejects missing pairs. The captured
constructor comparison covers all 432 bytes per body. The separate live
`003EDD08` comparison below uses the derived table. Timed base integration
at `003EDE40` still has generated test inputs only.

The targeted local-ISO stop `analysis/scene-svn0iguf/paused.json` confirms the
`002B1D88` entry blocks at runtime: `a2` is the XYZ delta vector, `a3` is its
reciprocal vector, and `t0` is the current XYZ point. The helper's local
candidate block remains unconnected. A separate `002ACE8C` return stop in
`analysis/scene-gbjcu5hm` shows one nonzero aligned child pointer in `v0` before
the caller copies it to `s1`; this is traversal progress, not a final hit. The
static caller listing resolves the branch policy: some paths force the
candidate to zero, current/previous-node repeats return zero, a zero candidate
otherwise returns the retained result flag, and other nonzero candidates loop.
`scene-j01_kg3j` captures a zero walker return at tick 6000. `scene-f9m53dcf`
captures the endpoint inclusion shortcut at tick 7500. Both paired exits
reached `002ACEB8` with retained zero and result zero. `probe_walk_decision`
checks the branch policy on Windows and emulated ARM64; `probe_walk_step`
also combines endpoint inclusion, optional traversal and the decision for ten
synthetic EE iterations with shared budgets. Repeat exits and a zero candidate
returning retained one still need live confirmation.

`tools/check_traversal_pair.py` replays the consecutive entry and return
stops from `analysis/scene-__ek4dfd`. The debugger images establish the
registers; the test checks tick, input equality, bias and live child result
against offline EE and native `geometry_advance_leaf` on Windows/emulated ARM64.

The latest local PCSX2 evidence is narrower than a gameplay-hit claim.
`002BF524` dispatches table `00506D00` slot `+58` to `002ACA90`.
`scene-i6hbb8nu` reached the nonzero branch after `001A2720` at
`002ACDDC`; `scene-y5u6pp22` reached the nonzero publication call at
`002BF538` and `00472A70`. These stops establish candidate/narrow-phase
acceptance and output publication, but not an impact callback or effect
semantics. The bounded argument, root-box and face-dispatch facts are recorded
in `analysis/scene-candidate-2aca90-contract.md`; tree-node scan and callback
semantics remain unresolved. See `analysis/scene-candidate-accept.txt`.
The updated `scene-lnmoaziq` capture also reads the accepted leaf table using
the 16-bit count width; it does not connect that observation to runtime
collision.

The constructor at `002B2DB0` installs table `00507150`. Its object slot
`+38` selects `002B2EC0` (`snapshot_transform`), clearing byte `+4A` and
copying four three-component vectors from `+10..+3F` to `+50..+7F`.
The concrete method depends on the object table at runtime. Two integrated
tests run this callback and the grid update through the record walker. A
move from group 3 to 8 visits the record again later in the same pass.

The holder is a separate object. The embedded layout from `002B8A50`,
`002B8A58` and `002BB608` places it at record `+20` and a body at `+C0`.
`002B6A40` installs the body at holder `+0C`. For `00507508` and `00507198`,
slot `+0C` selects `002B7030`, which calls `002B71F8`. It forwards
`004F7DF0` in `f12` to the body's table `0050C868`, slot `+20`.
`step_body` translates this target (`003EDD08`). Positive remaining time
after subtracting body `+1A4` triggers two vector additions and slot `+24`
(`003EDE40`). All paths clear pending vectors and roll forward three floats.
The host receives remaining seconds as float bits in the dispatch argument.
The scheduler that invokes this holder slot during normal play is unconfirmed.
The lifecycle fixture invokes `002B7030` explicitly after each pad update.
See `analysis/owner-scheduling-audit.md` for the distinction between that
holder slot and owner table `0050EA80` slot `+0C` (`0046D958`).

`tools/check_holder_dispatch.py` runs 17 cases over 204 local words. With
the body slots stubbed, it observes preparation `+28`, timed `+20`, and the
ready-byte clear before conditional pose publication. Redirecting a body
in a stub tests reload order; it does not demonstrate a live reassignment.

`tools/check_frame_timing.py` checks the instructions of the one-shot
override at `0025FA54` and `0025FB2C..0025FBA8` and tests a Python
translation. An unlocked zero nominal value takes the reciprocal fallback.
The runtime still receives its delta from the host.

`tools/check_motion_impact.py` checks `00468DF8..00468E58` with stubbed
services. A nonzero low return byte clears body `+280`, calls `00340EB8`
with selector 7 and copies 12 point bytes before dispatch through `+20`.
The guest byte test is specific to this caller. Native query errors remain
separate from hits. `runtime_bind_impacts` requires a bound scene and valid
`ImpactServices`. The host supplies a checked allocator, disjoint object
storage and a single allowed dispatch target. The scheduled hit path reads
`004F9F98`, allocates with selector 7, writes the point at object `+4` and
checks the slot through object `+60`. The host must discard provisional
effects and reinitialize the runtime if a frame fails after partial writes.
Direct queries never invoke these services. The actual handler remains unknown.

### Holder construction and membership boundary

The construction path beginning at `0046E940` allocates and binds a holder
through `002B69D8` and `002B6A40`. `0046EB70` loads the manager table and
`0046EB78` calls slot `+20`, which is `002B3110` for the observed table. That wrapper reaches
`002BB738`: a manager-owned `0x2C0` record is taken, the holder is stored at
record `+14`, manager index links are updated and the record's object link is
published.  The optional `002BBA40` relocation branch is controlled by the
third argument and is not taken on this observed call.  This establishes
dynamic manager-record membership, not child-tree insertion.

The separate path at `0046D650` looks up an existing record. With the
definition flag set it retrieves the current holder through `002B7E10`
and rebinds it in place. Both flag values reach manager slot `+40` for
a valid key. The record, holder address and key survive this operation.
The decoded path contains no call to `001827C8` or observed insertion
into a child owner's `+10` list.

The static scan in `analysis/holder-slot-0c-callers.txt` found no direct
`jal 002B7030`.  The known child walker at `00182744` dispatches the table
loaded from child `+00`; it is not evidence that it dispatches the holder
table at holder `+8C`.  The actual indirect caller of holder slot `+0C`,
startup membership and activation/deactivation rules remain unverified.

### Recycling a record and replacing its holder

`native/lifecycle.c` implements three distinct levels of this path:

1. `release_record` covers `002B9DC8` for tag 1 (regular, including group 1)
   and tag 5 (secondary). It adjusts a matching iterator before unlinking,
   returns the optional detached 12-byte auxiliary link and the 704-byte
   record to their group-zero lists, restores `record+14` to `record+20`,
   invalidates the old holder and object keys, and recycles the key. It
   requires object table `00507150` with `+20 = 004BDA20` (returns zero).
2. `register_holder` covers `002BB738` with an external holder. It takes
   a record, key and auxiliary link. Nonzero `a2` selects group 1 directly.
   Otherwise `002BB100` uses the shape radius, capped at half the cell
   width when updating the manager maximum. `grid_destination` computes
   the destination before writes; the checked grid path publishes the
   membership, tag and changed-record index. An empty record pool returns
   `FFFF` and writes that sentinel to the holder key. A failed check
   returns zero from the C API.
3. `update_holder_entry` covers one `0046E9F8..0046EBA4` iteration. The
   first matching definition in the registry at `004F7D34` supplies the
   key (`+C4`) and replacement flag (`+C8`). `002B7F20` resolves the
   manager key to the object. The entry receives its address and the
   object receives a 48-byte pose. The pose defaults to `owner+60`.
   With a parent at `owner+B0`, `00140370` searches 176-byte named nodes
   using `entry+10`, with both optional arguments zero. A match selects
   a pose via the node's halfword at `+6C`. A miss keeps the default pose.
   Both name searches use bounded byte equality and a stable registry.

The clear flag path returns `ENTRY_POSE_ONLY`. With the flag set, the call
at `0046EB2C` reaches manager `+34` (`002B3268`), which sets object byte
`+48` to one, clears `+4A`, and writes the counter plus one to `+44`
before release. The wrapper's state writes are separate from `release_record`.
The code constructs a fresh bodyless holder, sets its `+10` to the selected
pose, registers it through `+20` and stores the returned key in the entry.
`ENTRY_REPLACED` requires successful registration with the recycled key.
The low-level binding also supports a null body: it snapshots the object
pose and clears the six velocity words. Neither branch calls `002B7030`.

`RecordLimits` bounds the record, auxiliary, key and group arrays;
`EntryLimits` also bounds entries, definitions, nodes and poses. Supply
stable, disjoint storage through the checked bus, including a fresh
8-byte-aligned `0x90`-byte block in place of `00219E70`. The native port
does not implement that allocator. The entry operation stages at most 128
writes and rejects unsupported inputs before committing. A bus failure
during commit can leave partial state; discard that state. The individual
lower-level APIs also require reliable mapped writes. A missing definition
or key `FFFF` enters a permanent EE loop at `0046EB88`; native code returns
`ENTRY_ERROR` without reproducing the delay-slot write or the loop.

`tools/validate_records.ps1` and `tools/check_records.py` compare every byte
of each 64 KiB fixture on Windows and emulated Android ARM64. Fourteen EE
release cases include two immediate takes and five re-registrations. One
uses synthetic groups 33 and 43. Eight additional successful iterations
cover seven replacements and the clear flag. The tests also cover an empty
pool, 39 malformed low-level cases, two EE sentinel loops and 30 malformed
entries. Rejected cases must produce zero bus writes. The entry traces
execute the original manager calls and stub only the allocation within
that iteration. Inputs, including poses and grid dimensions, are synthetic.
The live capture did not trace those instructions. See
`analysis/holder-scheduler-audit.txt` for the evidence and stop addresses.

### Moving an allocated record

`place_record` handles two methods of manager table `005071C8`. Both
detach first, including when the destination equals the old group. They
leave the free lists, key stack, auxiliary link and iterator intact.

- `+40` (`002B3150`) marks the object through `002B2EA0` and moves a
  tag-1 record to the head of group 1 through `002BBDC8`. The marker sets
  `+48=1`, `+4A=0`, `+44=counter+1` with 32-bit wrap.
- `+3C` (`002B3198`) clears only byte `+48` through `002B2E98`. The call
  to `002BBF20` removes the record and reinserts it at the computed grid
  destination. Outside the grid the record stays in or returns to group 1.
  `grid_insert_detached` shares the head, tag, count and changed-list
  writes with the existing grid code. A second insertion can change list
  order; the changed-record bit prevents a duplicate notification.

`object_state_test` separates bus success from the result of `002B2E68`:
any nonzero marker returns true. Otherwise the **unsigned** timestamp must
be at least the current counter. At `FFFFFFFF` a new mark with stamp zero
still tests true; clearing its marker at that counter gives false.

The original tag-5 group-one path `002BBB18` publishes on the primary
head but leaves tag 5 intact. A subsequent `002BA2E8` unlink selects the
secondary head at `+6`, leaving a stale primary head in the isolated EE
test. Native code rejects this combination. Grid reinsertion of a tag-5
record from an ordinary cell is supported.

### Gameplay entries and record owners

`00452360` installs gameplay table `0050E298`. Its `+0C`, `+10`, `+44`
and `+48` slots lead to `004589F8`, `00453378`, `00453580` and `00454168`.
These methods use entries at `[gameplay+D4] + index*0x380`. Each entry's
`+8C` points to an owner array with a halfword count at `+90`. The
following translations cover individual operations for owner table
`0050EA80`. Their order across separate methods still needs a live trace.

1. `setup_record_owner` starts at `0046D69C` with a prepared name. The
   definition registry at `[004F7D34]+34` supplies a key for `owner+C4`;
   a miss or `FFFF` clears `owner+C8`. A valid key resolves the object
   into `owner+C8`. Definition byte `+C8` controls the null-body rebind
   and `holder+10 = owner+60`. Both branches park the record, then copy
   `owner+160` into `object+80`, including a zero value.
2. `link_entry_owner` covers `004539EC..00453A40`. For one pre-sized
   slot the name from `entry+84` selects the first equal `owner+1C` in
   the **other** registry array (`+4C`, count `+50`). The owner goes into
   the `+8C` array. Owner `+58` stores the entry at `owner+164` and puts
   a 20-byte type-3 callback at `owner+160`. Its target is `0046DA00`,
   its context is the owner, and callback `+08` is untouched. The host
   owns array sizing, name lifetime and fresh callback storage.
3. `activate_entry_owner` covers one `00454318` iteration. Owner `+60`
   (`0046D7B8`) receives `[entry+8]`, constructs a fresh `0x80`-byte
   block at `[owner+C0]`, saves the composed pose and sets its destination
   to `owner+60`. `0039A158` installs the associated links. The caller
   writes `owner+0C=1`, invokes `+10` and calls `0046D780` directly.
    The host supplies fresh storage and the final 48-byte pose. The
    independently recovered `00147730`/`001477C8` inverse is exposed by
    `owner_pose_inverse`; the following `00144850` VU composition remains
    outside this test. Source identity, bounds and finite pose words are
    checked. The original constructor and binding instructions run in the
    reference fixture.
4. `activate_record_owner` implements `+10` (`0046D5E0`). For a bound
   block `00191520` restores the saved pose to `owner+60` and zeros the
   two vectors at block `+40/+4C`, byte `+58` and word `+6C`. It then
   sets `owner+CC=1`, clears `owner+168`, publishes a nonzero callback
   to `object+80`, calls `restore_owner_record` and copies `+178` to
   `+17C`. Restoration skips key `FFFF`; otherwise it invokes manager
   `+3C`. Thus the `00454318` path restores **twice**. A separate call
   at `00453504` dispatches `+10` alone.
5. `update_record_owner` implements owner `+0C` (`0046D958`) with a
   null `+B0` parent. It copies `owner+60` to `object+10` when present,
   advances two optional `+B8` values with the frame delta, and submits
   the owner to the bounded queue when byte `+0C` is set. This method
   leaves the record's grid membership untouched.

The per-entry call `00458AC8 -> 004566D8` also accesses this array.
`record_owner_motion` reports the next service for one `00456FA4`
iteration. Slot `+5C` returns `[owner+C0]`. A clear `owner+168` selects
`00191008` with `[entry+8]` in `a1`; a nonzero byte selects `00190A28`
with the delta in `f12`. `00457378` has the same selection. The API stops
at the call. The tail of `0046DA00` can set `+168=1`, clear `+CC` and
clear `object+80`. Its actual trigger and effects remain open.

Each public mutation uses a separate bounded staging buffer. Supply stable
and disjoint storage, and discard the state if a bus store fails during
commit. A sequence of successful API calls is not a single transaction.
`tools/validate_placement.ps1` exercises the isolated EE ranges with
synthetic inputs. Its combined link, activation and update fixture uses
a host-selected order. It checks that activation restores twice and the
later pose publication alone leaves the grid unchanged. The service tests
stop before motion execution and force the alternate selector explicitly.

### Owner pose inverse

`00147730` copies the four XYZ groups at its input into scratch and invokes
`001477C8` in place. The first three groups are transposed and the last group
becomes `-R^T*t`. `native/pose.c` exposes this proven operation as
`owner_pose_inverse`, supporting aliased input/output and committing no output
for null, non-finite or overflowing values. `owner_pose_compose` separately
implements `00144850`. The geometry suite compares 1,000 in-place products
against the local instruction interpreter and independent integer products.
The activation fixture still supplies the final pose; general VU rounding
and the full owner schedule remain open.

### Entry-object dispatch identity

The factory at `002516B8` selects `0024FE68` for type 3 and `002505F0` for
type 4.  The base constructor `0024EB98` writes table `00505F70` at object
`+30`; the type-3 and type-4 constructors replace it with `00505EE0` and
`00505E98`, respectively.  Static table inspection gives the same `+0C`
target for each:

```
00505F70 + 0C = 0024EF40
00505EE0 + 0C = 0024EF40
00505E98 + 0C = 0024EF40
```

`00458AA4` loads the target; the `jalr` at `00458AA8` dispatches the factory-created entry object to
the common callback `0024EF40` with `entry + 0x138` for both observed
types.  Other table slots remain type-specific.  This identifies that call
as entry-object gameplay dispatch; it does not identify the holder scheduler
or change the unresolved holder loop.

### Entry gate and observed frame order

The routine beginning at `004589F8` iterates entries from
`*(manager+0xD4)` with a `0x380` stride and count `*(manager+0x118)`.
When byte `manager+0xEC` is set, `004528F0(manager,index)` runs first.
Let `aux = *(entry+0x164)`. A null `aux` goes directly to dispatch.
Otherwise `00458A48` reads `child = *(aux+0x0C)`. A non-null child with
byte `child+0x264` set also goes directly to dispatch. In **both** other
cases (null child or clear byte), the code reads the float at
`*(aux+0x18) + 0x10`. It dispatches when that float compares `<= 0`.
There is no null check on the `+0x18` pointer in this path.
The branch at `00458A8C` on a failed comparison jumps to `00458AEC`,
with the entry array reloaded by the branch-likely delay slot. It skips
the virtual call **and** all four following calls, resuming at publication.
See `analysis/entry-loop-full.txt`, `00458A20..00458AF8`.

The observed post-callback order is `004579C0` (only when manager `+0x114`
is positive), `004566D8`, `004575C8`, then `00458688`; the loop then
publishes entry state and advances by `0x380`.  This establishes an
entry-object gate and order, not holder activation or the unresolved holder
scheduler.

### Gameplay scheduler boundary

The recovered listing at `00458AC8` calls `004566D8` with `(s0, s1)`. In the
same per-entry loop, the observed order is `004579C0`, `004566D8`,
`004575C8`, then `00458688`; the loop compares `s1` against the count at
`s0+118` and advances its entry base by `0x380`. `004566D8` derives its
entry from `*(s7+0xD4) + a1*0x380` and performs additional virtual calls and
state writes. It is therefore not evidence that holder table slot `+0C`
(`002B7030`) is the normal frame scheduler.

`runtime_tick` continues to use an explicit checked holder loop followed by
the child update tree. The original holder caller, startup membership,
activation/deactivation rules and complete frame order remain unresolved;
`analysis/scheduler-boundary.txt` records the evidence and the deliberately
unchanged boundary.

The 2027-01-01 closure audit is in
`analysis/phase3-phase4-closure-audit.md`. It keeps the measured outer-loop
cadence separate from unknown holder cadence and documents the static
`002BC1F0` and `004589F8` dispatch boundaries. `tools/check_physics_trace.py`
validates a bounded, paired debugger trace before it is used for replay. Its
tests cover the trace contract only. No live
`002B7030` caller or changing-scene schedule is present, so this evidence does
not authorize replacing the synthetic default.

## Body integration and validation

### Independent embedded motion in PCSX2

`py -3 -B tools/check_motion_capture.py analysis/physics-djsmsu7u --stops 39 93 --arm64`
validates 11 paired chains with a single receiver at object `+130`. It
checks the PC, both link instructions and delay slots, stack frames, table
slots, frozen counters, `f12` panes and return registers. The private
probe snapshots `schedule_motion` immediately before `step_body`, then
records the input to `0049BB30` and supplies its observed return state.
All 108 words matched at each of those two entry points and at the final
wrapper return on Windows and emulated ARM64. Only the maintenance counter
changed. A model of the diagnostic impulse writes on a separate copy
changed `+A8/+AC/+B0`. There is no live nonzero force comparison or outer
clock window in these stops.

`tools/capture_physics.py --play --motion` keeps the holder, body, partial
and return breakpoints, omits repeated loading bindings and watches the
derived cap/reset service calls by RA. It reads eight additional words
for table `00513D10`. The timing trigger uses the previously seen table
address and counter as a hint only; the physical controller trigger also
remains available. Validate each new receiver from its own stopped data.

`py -3 -B tools/check_motion_capture.py analysis/physics-isx4h8q1 --arm64`
uses the `--integrated` adapter. It passes the input body, object parameters,
seed, time arguments and constraint words. The child output buffer starts
empty. The adapter runs `schedule_motion` → `step_body` → `step_derived_angular`
and snapshots all four boundaries. The previous native wrapper output must
match the next captured producer input before it is reused for a consecutive
tick on the same body. All four chains matched on Windows and emulated
ARM64. Separate comparisons covered four first service inputs and eight
service returns. Only the last two chains lie between consecutive
`001005C8` boundaries (stops 21–47).

The nonpositive linear count bypasses `0049B6C8`. For positive angular
counts, `0049C458..0049C58C` uses the angular velocity after the cap,
adds `dt * omega` to the vector at `+CC` and projects the result with
`+1BC` for counts 1 and 2. At squared length at most `1e-6`, `003EEB30`
returns zero and `003EE8E8` skips the virtual callback. The offline
adapter rejects larger displacements and positive linear counts. Discard
the working copy on any failure. Ten interpreted cases exercise both
momentum paths with angular counts −1 through 3, nonzero inputs, a
speed limit and small angular displacements. The three displacement
words and all 116 body words matched through `003F0120`.

### Partial steps on the independent entry path

The checked `004566D8` path uses body `*(manager+0xD4) + index*0x380 + 0x1C0`.
It starts `f21` at `[004F7DF0]` and computes `f20` as
`[005010D4] * (f21 / [004F7E24])`, with `005010D4` holding `0.016f`.
While `f20 < f21`, `004567D8` subtracts `f20` from `f21`, two calls to
`003EED68` update pending force and torque, and `00456924` calls `003EE270`
with `f12=f20`. The final call at `00456E20` passes the reduced `f21` to
`003EDD08`. The receiver is independent of the regular grid holder walk.

`step_body_partial` translates `003EE270` for offline base-body replay.
It saves all six force words, adds the pending vectors and dispatches
`+24` with the full partial delta. It then restores the six words, clears
the pending vectors and byte `+108`, and adds the delta to `+1A4`. It leaves
displacement publication to the final step. `step_body` subtracts `+1A4`
from its own argument before deciding whether to integrate. Both paths
reject nonfinite sums; discard the working snapshot after a failed dispatch
or write. The runtime never inserts partial steps on its own.

`powershell -NoProfile -ExecutionPolicy Bypass -File tools/validate_partial_body.ps1 -Arm64`
executes the checked entry loop through `00456E28` with two owner calls
stubbed and an empty contact list. Five synthetic inputs exercise 0, 0, 1,
1 and 2 partial calls. With partial calls, the final step skips integration
in these cases, including exact equality at `0.015625f`. Windows and
emulated ARM64 matched the interpreter on 108 words for each of the four
partial and five final calls. Each replay starts from its measured synthetic
entry snapshot. No live timing, contact response or owner behavior is implied.

### Base body

`integrate_body` (`003EDE40`) branches on byte `+1A0`. In the ordinary path
it adds impulses at `+A8` and time-scaled terms at `+90` to the six momentum
components at `+28`. It scales linear momentum by `+04` and caps speed at
`+20`. The alternative path calls `body_terms` (`003EE3E0`) for two
increments and a matrix, then derives momentum from the updated velocities.
The field names describe inferred roles.

The solver reads the 3×3 portions of the blocks at `+110`, `+140` and `+170`.
It eliminates linear motion, builds the world inertia tensor from `+08`
and the basis, solves for angular change, then recovers linear change.
`00147468` leaves the input intact on a rejected inverse. `001483A8` uses
entry and minor magnitudes to choose the full solve, projected rank-two
or rank-one paths, or a fallback vector at guest `0073BF58` for a zero matrix.

Both paths advance position `+84`, including displacement `+C0`, and limit
angular velocity in local coordinates (`003EFD88`, limit `+24`). Rotation
uses `+CC` plus elapsed time times angular velocity. Above squared magnitude
`1e-6`, it applies an axis-angle matrix to the basis at `+60`, dispatches
slot `+50` and recomputes angular velocity. The observed target `004BDA70`
returns immediately. The sine and cosine polynomials (`00143BF8`, `00143AD8`)
use single-precision range reduction and arithmetic with contraction disabled.
Reset (`003F0120`) accumulates displacement at `+D8`, clears transient fields
and calls `maintain` (`003ED778`) when the incremented counter at `+1A8`
exceeds 512. A zero basis vector triggers an identity reset. Otherwise the
routine normalizes the second vector and rebuilds the others by cross products.
It advances the shared 32-bit seed at `00770D30` and writes bits 23–30 to
the counter. The bus must map that word for both reads and writes.

`tools/validate_grid.ps1` compares all 64 KiB per synthetic fixture. Twelve
grid cases and one direct transform use a narrow interpreter for the packed
loads, QFSRV and VU operations. The direct case also checks all three outputs
against hand-computed values. Nineteen timed cases cover ordinary integration,
both caps, solver ranks zero through three, rejected inversion, sub-threshold
rotation, a large angle, maintenance and zero and negative remaining time.
The tests check guest branch addresses and mirror the shared seed into each
snapshot at `+12C`. The interpreter starts at the
holder with preparation skipped and transform pointers aliased. C starts at
the body method. Both record the arguments and adjusted vectors on entry
to `003EDE40` and execute the solver and maintenance code when selected.
Host floating-point comparisons do not establish bit accuracy on EE hardware.

## Derived-body constraint boundary

`step_derived_pre_service` follows both branches of `0049BB30` through
`0049C2AC`. With byte `+1A0` set, it uses the translated `003EE3E0`
solver. With zero it branches to `0049BE80`. The signed counts at
`+1C8` and `+1CC` select the update in either path:

- non-positive: skip that linear or angular update;
- one: add the component projected onto the vector at `+1B0` or `+1BC`;
- two: add the complementary component;
- three or greater: add the unprojected delta.

The solver's linear velocity and mass-scaled momentum are written at `+40`
and `+28`. The angular velocity is written at `+4C`, and `+34` receives the
tensor-times-angular-velocity result. The ordinary path computes
`impulse + dt * force` before adding the selected delta to momentum.
It recomputes linear velocity with inverse mass. For angular counts one
and two it converts the delta through `003EF138`, projects in angular
velocity space and converts back through `003EF050`. The angular cap
recomputes angular velocity later. `next_service` reports the first
target: `003EFD88` when the angular count is positive,
`003F0048` otherwise when the linear count is positive, and `003F0120` when
both are inactive. The `5840....` branch words at `0049C2B0` and `0049C2C4`
are signed branch-likely tests; the differential harness models their
`BLEZL` behavior.

`tools/validate_derived.ps1` executes the checked instructions for every
pair of counts from −1 to 3 in the ordinary, solver and rotated ordinary
cases. All 75 matched the native 12 velocity/momentum words and the
first service target. The negative cases require sign extension on `lw`.
The former zero-mode fixture skipped instruction execution and could not
show that even two zero counts reach `003F0120`.
