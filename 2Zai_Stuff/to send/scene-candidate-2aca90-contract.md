# 002ACA90 bounded contract

This note records only the parts recoverable from the local stage-2 listing
and paused PCSX2 captures. It is not a replacement for the unresolved
candidate callback.

## Inputs and scratch

At the call from `002BF524`, `002ACA90` receives the candidate context in
`a0`, a local segment in `a1`, and a scratch/result block in `a2`. The caller
supplies the local segment as two XYZ groups at `+04` and `+10`; the routine
uses the first group as the start and the second as the end. `f12` is copied
to scratch `+1C` before any narrow-phase work.

The candidate context's `+7C` word is the receiver/tree root. The root bounds
are the six floats at receiver offsets `+00,+04,+08,+0C,+10,+14`, and the
child base is at `+18`. `002B1438` checks the start against these inclusive
bounds. For an inside start, `002B1CE0` selects one child using the sign of
`(midpoint - start)` with x/y/z bits `0/1/2`; a child is `base + index*0x20`.
This agrees with the checked `geometry_start_leaf` helper.

For an outside start, `002B1760` receives the same receiver and segment and
performs the segment-versus-root-box path. Its `a2` argument is an output
XYZ block: on success the helper writes the segment's clipped entry point
there. Its `a3` argument receives a three-float direction copied from the
local direction table selected by the entry-plane classification. A zero
return increments the candidate miss counter and exits; a nonzero return
supplies those outputs for the later tree walk. The table's direction
semantics and the remaining scratch words are not exposed as a public native
contract.

The local `002B1760` words were differentially executed against the checked
`geometry_segment_box` helper for 135 deterministic outside-start cases. The
status and `a2` clipped entry point agree, including the listing's reciprocal
then multiply rounding order. This does not validate the unresolved `a3`
direction-table contents or the later traversal.

## Proven face dispatch

The broad path eventually selects a 16-bit face index from the leaf table at
`+1A + 2*s2`, checks the per-candidate bitset whose base pointer is stored at
the object `+80`, and forms:

```
face     = object[+6C] + (index << 5)
vertices = object[+68]
```

It calls `001A2720(face, ..., local_segment, result)`. On a nonzero return
the caller publishes `index` to result `+24`, then continues the nearest-node
search. The paused stop at `002ACDDC` proves this acceptance branch, but does
not prove impact, damage, effect, or final query semantics.

Inside `001A2720`, `s2` is copied directly from the caller's `a2` and is used
as the local-segment pointer (`s2+04` and `s2+10`). It is not the face index
and does not reorder the face halfwords. The caller computes the face address
from `index << 5` before the call; the vertex-base pointer in `a1` is likewise
passed unchanged.

The saved `scene-i6hbb8nu` stop provides a concrete local example: selected
face index `2301` has halfwords `+10=2313`, `+12=2310`, `+14=2314`, and
`+16=0`. It exercises the first three-index path without the conditional
fourth-vertex retry. This validates address formation and publication, not
the contents of the referenced vertex array.

The face selector itself is now available through
`geometry_indexed_face_vector`: face halfwords `+10/+12/+14` load the first
B/E/F triangle, while `+16` is consulted only for the conditional retry.
The adapter remains separate from `002ACA90` until the receiver mesh and
node-entry layout are recovered.

The pre-face scan at `002ACC78` is now structurally bounded by the listing:
the current node's `+0x18` field is null-tested as the non-leaf gate, while
`+0x1C` is a leaf-table pointer. The leaf table has six XYZ bounds at
`+0/+4/+8` and `+0xC/+0x10/+0x14`, a 16-bit entry count at `+0x18`, and
packed 16-bit face indices starting at `+0x1A`. `002ACCC0..002ACD34` skips
the table when an axis has both endpoints strictly below its lower bound or
strictly above its upper bound; touching a bound remains eligible. The
host-only `geometry_leaf_entries` boundary applies this recovered layout and
adds an explicit count cap without wiring the result into runtime collision.
The accepted-face stop `analysis/scene-lnmoaziq` supplies one runtime
instance: table count 6, indices `2189..2194`, and finite six-float bounds.

## Traversal refinement

The local `002B1D88` listing narrows the remaining tree work. It computes
per-axis slab parameters from the segment scratch, combines the three axes,
constructs a point on the segment at the selected parameter, and then calls
`002B1438` followed by `002B1CE0` when the point is not already inside the
current node. Thus the post-`002ACC78` path is a ray/slab-guided child walk,
not an unbounded scan of all eight children. The exact parameter scratch
ownership and the previous/current-node return policy still require a paused
trace before adding a native traversal API.

The static caller now gives a bounded scratch map for that trace. At
`002ACE7C`, `a2=sp` points to the three segment deltas at `sp+0/+4/+8`;
`a3=sp+16` points to their reciprocal values at `sp+16/+20/+24`; and
`t0=sp+32` points to a copied current segment point whose XYZ values are at
`+0/+4/+8`. `002B1D88` builds its candidate point in its own local stack,
passes that local block to `002B1438`, and returns the selected child result
from `002B1CE0`. The caller stores the returned value in `s1` and compares it
with the previous-node and fallback words at `sp+132/+136`; these comparisons
remain unresolved without a stop at the helper entry and return.

A new local-ISO stop at `002B1D88` (`analysis/scene-svn0iguf`) confirms the
contiguous argument blocks at the actual entry, before the helper's `-0x50`
prologue adjustment. The register pane shows pre-prologue
`sp/a2=01F7F550`, `a3=01F7F560`, and `t0=01F7F570`; the corresponding XYZ
values are respectively
`(-3.4218273, 0.6373470, -1.7842369)`,
`(-0.2922415, 1.5690039, -0.5604637)`, and
`(16.0, 0.7379463, -18.6000004)`. This is direct input evidence, but one
entry stop does not identify the semantic names of the first two vectors or
prove the return policy.

A matching return stop at `002ACE8C` (`analysis/scene-gbjcu5hm`) shows a
nonzero aligned child pointer in `v0` (`011BDF8C`) immediately before the
caller copies it to `s1`. This proves the helper returns a traversal child
result in this path, not a final published collision hit. The caller's
previous-node/fallback comparisons and the zero-result policy still need
multiple return cases.

The `scene-i6hbb8nu` capture independently confirms the child address rule.
Using its local start point, the six recorded node transitions select child
indices `3, 4, 1, 4, 5`, and each next address equals
`child_base + index*0x20`. This is direct runtime evidence for the x/y/z
bit order already used by `geometry_start_leaf`.

## Still unresolved

- The remaining `002B1760` entry/exit parameter scratch and direction-table
  semantics.
- Additional runtime no-overlap and empty-table cases.
- Whether the callback's nonzero result is a final candidate hit or only an
  accepted node requiring the later `002B1D88` search.
- The manager services after publication (`+10C`, `+0B8`) and all impact/effect
  behavior.

The safe implementation boundary remains a checked host hook for the
candidate narrow phase, with `-1` for malformed state, `0` for a bounded miss,
and `1` only for an explicitly published hit.
