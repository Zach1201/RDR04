# Z.ai lead task — collision evidence and broadphase boundary

You are the collision-recovery lead for the Red Dead Revolver native Android
ARM64 port. Work directly in the repository checkout. Do not commit, push,
reset, or discard unrelated work.

## Parallel-work boundary

Qwen is already performing the read-only audit of `002B1D88` in
`analysis/QWEN_TRAVERSAL_TASK.md`. Do **not** duplicate that audit, and do not
edit its task/report while it is in progress. Do not wire `002B1D88` into the
runtime based on incomplete evidence.

## Read first

- `CHECKPOINT.md`
- `NATIVE_UPDATE.md`
- `analysis/scene-broadphase-2bd528.md`
- `analysis/scene-candidate-2aca90-contract.md`
- `analysis/scene-leaf-table-lnmoaziq.md`
- `analysis/pcsx2_scene.py`
- `native/geometry.c`
- `native/runtime.c`
- `tools/validate_geometry.ps1`
- `tools/validate_runtime.ps1`

## Mission

Independently verify and, only where the local ISO evidence proves it, improve
the bounded collision evidence layer:

1. Audit `002BD528` category order, predicate short-circuiting, manager-array
   source order, post-filter order, and the quantized-index argument. Cite
   exact instruction addresses, listing lines, paused fields, or fixture
   fields. Classify every conclusion as **PROVEN**, **PLAUSIBLE**, or
   **UNSUPPORTED**.
2. Audit the leaf-table boundary (`node+1C`, bounds, count, packed indices),
   including count width, strict outside tests, touching-bound behavior,
   malformed reads, output-capacity handling, and atomicity.
3. If a missing contract can be proven, add the smallest host-only fixture or
   helper and its validator. Keep enumeration, acceptance, nearest selection,
   publication, and final result as separate stages.
4. Do not expose unresolved guest callbacks, direction tables, node-child
   selection, impact, damage, effects, or gameplay semantics as native
   behavior. Keep the existing `-1` error / `0` miss / `1` hit contract and
   fail closed on malformed pointers, invalid floats, invalid indices, exhausted
   budgets, and unknown return codes.
5. Preserve all existing vector, scene-query, lifecycle, owner, scheduler, and
   replay behavior. Do not replace proven code with an approximation.

## Validation

Run the relevant checks, at minimum:

- `tools/validate_vector.ps1`
- `tools/validate_geometry.ps1`
- `tools/validate_native.ps1`
- `tools/validate_runtime.ps1`
- `py -3 -B analysis/test_pcsx2_scene.py -v`

## Deliverables

- Make only evidence-backed code/test/doc changes.
- Add or update a focused report under `analysis/` describing the exact
  evidence and remaining gaps.
- Report changed files, commands and results, every confirmed register/index
  mapping, and why each new fixture distinguishes competing interpretations.
- If no safe implementation change is justified, leave code untouched and
  produce a rigorous audit report instead.
