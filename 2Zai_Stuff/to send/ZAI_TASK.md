# Z.ai read-only audit task

Audit the supplied leaf-table evidence and host boundary independently. Do
not modify files, run the ISO, or infer behavior that is not supported by the
provided evidence.

Please classify each finding as **proven**, **plausible**, or **unsupported**,
and cite the exact filename and line/field where possible:

1. Verify the runtime leaf-table layout: node `+1C`, six bounds, 16-bit count
   at table `+18`, and packed indices at `+1A + 2*i`.
2. Verify whether `analysis/scene-lnmoaziq/paused.json` really supports the
   claim of count 6, indices `2189..2194`, selected index `2189`, and the
   stated bounds.
3. Audit the recent `analysis/pcsx2_scene.py` sampler changes, especially the
   16-bit count read and the distinction between the start-path leaf and the
   accepted face leaf.
4. Audit `geometry_leaf_entries` and its fixtures for layout, strict
   outside tests, touching-bound behavior, malformed-input handling, and
   whether its `-1/0/1` semantics overclaim anything.
5. Identify the smallest next local-ISO captures needed to resolve:
   - a no-overlap leaf-table case,
   - an empty leaf-table case,
   - `002B1D88` zero return,
   - previous/current-node equality and fallback behavior.

Do not recommend wiring the host helper into runtime collision unless the
provided evidence proves the missing contracts. Do not invent impact, damage,
effect, or gameplay semantics.
