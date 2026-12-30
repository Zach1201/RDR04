# Scene query milestone (002BF168)

Evidence: `analysis/query.txt` (002BF168..002BF5E0), `scene-candidate-2aca90.txt`,
`scene-candidate-accept.txt`, `query-manager.txt` (002B82D8, 002B84A0, 002B8628),
`query-enum.txt` (002BD528), `scene-query-446680.txt` / `scene-query-4467e0.txt` (another
slot +E4 caller at 00446880). No ISO, emulator or generated binary was used.

## 1. Data structures and offsets

| Object | Offset | Meaning (source) |
|---|---|---|
| query output (`a2`, sp+160 in the caller) | +00 | published word; cleared at 002BF2C0, read at 002BF584/002BF5B0 |
| | +1C | limit float, 2.0 at 002BF2C4, passed as `f12` per candidate (002BF508) |
| segment (`a1`) | +00 | word, copied to sp+0 and sp+32, passed to the receiver as `a1+0` |
| | +04..+0C | start (sp+4..) |
| | +10..+18 | end (sp+16..); snapped toward start at 002BF1F4..002BF2A0 |
| manager | +84 | method table; slots +110, +10C, +0B8 and +E4 used here |
| | +18, +44, +62, +78 | halfwords cleared by 002B82D8 in that order |
| record (002BD528) | +00/+02 | next/prev halfword indices, +10 group, +14 holder, 704 bytes |
| holder | +00 | object (002B86E0 path) |
| candidate object (`s0` from 002B8180) | +04 | parent; `+0C` of it is the receiver (002BF374/384), same path as 002B8628 |
| | +10/+14/+18, +1C/+20/+24, +28/+2C/+30 | three rows applied with MULA/MADDA/MADD (002BF3F4..002BF514) |
| | +34/+38/+3C | position subtracted before the rows (002BF3B4..) |
| receiver result area (`a2` = sp+64) | +04 point, +10 vector, +1C fraction, +20 scalar, +28 flag | geometry_face_result mapping; +1C written by 002ACAE0 |

## 2. Original call order (002BF168)

1. Copy segment; for each axis: equal or `|end-start| < 1e-5` (0x3727C5AC) sets end = start.
2. `002B82D8(manager)`; `out+00 = 0`; `out+1C = 2.0`.
3. table `+110(manager, start, end)`.
4. `002BD528(manager, start, end, ...)`; zero jumps to step 8.
5. For list `s3 = 0..3`: `002B8118(manager, list) & t2`; zero skips. `002B80B0(manager, list)` count; `<= 0` skips. For each index: `002B8180(manager, index, list)` = object.
6. Per candidate: receiver lookup, local start/end = rows · (p − position), `f12 = out+1C`, table slot `+58(receiver, local segment, result, f12, ...)`. Nonzero: `00472A70(out, result, object)` then table `+10C(manager, list, index, 0)`. The loop continues.
7. After all lists: if `out+00 != 0`, `004728C0(out, out[00]+16)`.
8. Table `+0B8(manager)`; return `out+00 != 0`.

## 3. Acceptance and rejection

- Candidate: slot +58 returns zero (002BF52C) — no publication, no +10C.
- Receiver entry (002ACA90): stores `f12` at result+1C (002ACAE0). Inside start: `002B1438` then `002B1CE0` (002ACB70/002ACB78); a null leaf returns 0 (002ACC48 → 002ACEB8). Outside start: `002B1760` (002ACBB0); zero returns 0 (002ACBC0 → 002ACEB8). Narrow phase `001A2720` is called at 002ACDC4 and a face is rejected when `limit < t` (001A28A4).
- Native fail-closed (-1, not in the original): missing hook, null/misaligned manager, output, object, parent or receiver, non-finite geometry or fraction, fraction outside [0,1] or above the limit, hook error, exhausted budget, failed publication or notification store.

## 4. Output fields

- `out+00`: object pointer written by publication (002BF534 passes `s0`, the object).
- `out+1C`: limit. Reloading it per candidate is evidenced (002BF508); that publication writes the accepted fraction there is an inference kept inside `scene_publish` and the host publish hook.
- The runtime adds the world hit point at `out+04..+0C` as a host extension.

## 5. Final return value

`sltu v0, zero, out[00]` at 002BF5BC after `+0B8`: 0 or 1 only. The candidate status
itself is never the query result.

## Not translated

`002ACA90` traversal body (002B1760, 002B1D88, 002ACA48, 001A2720), `002BD528`
broadphase, `002B8118/002B80B0/002B8180`, `00472A70`, `004728C0`, `00468B18`
(itself not supplied), and manager slots +110/+10C/+0B8. Each is a required host
hook; `runtime.c` supplies explicit accepting stubs for the services, a list walk
for enumeration and the sphere test for slot +58.
