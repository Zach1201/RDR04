# Accepted leaf-table capture

This is a local PCSX2 observation from `scene-lnmoaziq`, stopped at
`002ACDDC` after the chapter route and local `shot` inputs. It is evidence
from the supplied ISO only; it is not redistributed game data.

- accepted face index: `2189`
- accepted leaf node: `0x01146E98`
- leaf-table pointer at node `+1C`: `0x01147CD8`
- table count at `+18` (16-bit): `6`
- sampled packed indices at `+1A + 2*i`: `2189, 2190, 2191, 2192, 2193, 2194`
- table bounds, decoded from the six raw words:
  `lower=(10.4772100, -1.7043300, 12.1084099)`
  `upper=(12.1652203, -1.2989200, 13.4559097)`

The frame's selected `last_index` is `2189`, matching the first table entry.
The corresponding `face_words` record has vertex halfwords
`2201, 2202, 2205` followed by `0xFFFF` words, so this capture exercises the
first three-index face path. It confirms one successful runtime leaf-table
layout and contents, but does not establish traversal fallback, empty-table,
or miss behavior.
