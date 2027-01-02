"""Read low GPR words and f12 from the reviewed private Windows debugger layout.

Only accept exact 8x11 green-channel masks from manually transcribed panes.
An unknown digit, stale pane or layout change must never select an EE pointer.
"""
import hashlib
from pathlib import Path

from PIL import Image

ANALYSIS = Path(__file__).resolve().parents[1]/"analysis"
REFERENCES = (
    ("body-s7kb96z1/arguments-1.png",
     "40943ff4f5e4f30bfadaffb4e55bbcaa065ed5204c9430279cc77f606576fdb2",
     "3F800000 0050C868 0000FFFF 00DCFCA0 00000003 00022610 00022620 007A2700 "
     "0002261F 004F8118 FFFFFFFF 00000004 00000001 000003D7 00DD254E 00DCFCA0 "
     "00DCFE50 00DCD0B0 00DCFBE0 000000C6 0000FFFF 00DCFBE0"),
    ("body-s7kb96z1/registers-1.png",
     "2972c0cda9b3abd6c7583125e09356fe3beb43ef7a9f494392eca93e41a50f35",
     "FFFFFFFF 00000004 00000001 000003D7 00DD254E 00DCFCA0 00DCFE50 00DCD0B0 "
     "00DCFBE0 000000C6 0000FFFF 00DCFBE0 FFFFFFFF 0074F853 00000008 70030C13 "
     "00000000 00551FF0 01F7F8E0 005077C0 002B8A60 003ED3DC"),
    ("physics-mpqs1hie/arguments-1.png",
     "b612946a8a62c1b1c99e084274b1def75ddef3478cab362545deef47cc6403cb",
     "B000F000 00760000 0000031C 00000002 00760000 00081FC0 01F7F9A0 00081FC0"),
    ("physics-4kikxa57/arguments-1.png",
     "e8ca47033ab58f44d87483158c341753fbe624c5193dba45d5756ca00245d5a5",
     "3F800000 00DF21CC 00DF21A4 00DF21BC 00000000 00DF1F78 00DF1F84 00DF2040 "
     "00DF1FE0 00DF2040 00DF1F40 00DF1FE0 00DF2120 00DF212C 00DF2138 0177EAD0 "
     "0177EAF4 00DF1FE0 0000027A 00DF2190 00DF1F20 00DCD0B0"),
)
# Additional manually reviewed s3 glyphs from the odd scanline position.
KEY_REFERENCES = (
    (2, "6676688c9f69ded2dd584d9678694b7103bce2ac2bf58fc3d68a1ec6d608c107", "00000279"),
    (6, "c4d64d92477ce6fb97bcb868a032ede3eb6bf6a2cfc1e86cf2c8509dabc894c4", "00000275"),
    (14, "8f3231fa3daf7a91de8272c7fba776bf943904fa7df86f9d12d9feec9828a7ad", "0000026D"),
)


def cells(im, row, left=773):
    y = 158 + (35*row+1)//2
    for i in range(8):
        x = left + 9*i
        # The ninth pixel can include the next character's left edge.
        yield bytes(v > 140 for v in im.crop((x, y, x+8, y+11)).getchannel("G").tobytes())


def alphabet():
    known = {}
    sources = [(filename, digest, 1, text) for filename, digest, text in REFERENCES]
    sources.extend((f"physics-djsmsu7u/arguments-{stop}.png", digest, 19, text)
                   for stop, digest, text in KEY_REFERENCES)
    sources.extend((
        ("physics-djsmsu7u/arguments-79.png",
         "bf899d1b874cffa3e88dfa00c068ca8c74ebc11ab1786e12365196bb29c5c07b", 21, "2D20B40B"),
        ("physics-djsmsu7u/arguments-92.png",
         "383a6b90455b4498a6a16b4014d931e1ee85d789267e6ed1b952acba1cc5740e", 2, "0000000B"),
    ))
    for filename, digest, first, text in sources:
        path = ANALYSIS/filename
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unverified calibration pane {filename}")
        with Image.open(path) as im:
            for index, value in enumerate(text.split(), first):
                for mask, digit in zip(cells(im, index), value, strict=True):
                    if known.setdefault(mask, digit) != digit:
                        raise ValueError("Ambiguous debugger glyph")
    if len(set(known.values())) != 16:
        raise ValueError("Incomplete hex alphabet")
    return known


def pc_box(im, *, stepped=False):
    # Green squares mark all breakpoints. The blue row identifies the PC.
    # A debugger step to the holder's RA need not land on a breakpoint.
    if im.width < 1200 or im.height < 568:
        raise ValueError("Debugger window too small")
    blue = [y for y in range(148, 562) if im.getpixel((1040, y))[:3] == (0, 88, 208)]
    if blue == list(range(338, 355)):
        y = 341
    elif blue == list(range(355, 373)):
        y = 359
    else:
        raise ValueError("Debugger highlight changed")
    green = [i for i in blue if im.getpixel((1032, i))[:3] == (0, 255, 0)]
    if green != list(range(y, y+8)) and not (stepped and not green):
        raise ValueError("Debugger PC marker changed")
    return (1060, y-4, 1140, y+14)


def f12(folder, stop, known):
    with Image.open(folder/f"fpr-{stop}.png") as fp, Image.open(folder/f"arguments-{stop}.png") as top:
        box = pc_box(top)
        label = fp.crop((8, 367, 43, 381)).convert("RGB")
        if (fp.size != top.size or pc_box(fp) != box or
                fp.crop(box).tobytes() != top.crop(box).tobytes() or
                hashlib.sha256(label.tobytes()).hexdigest() !=
                "e40104708129b591885ae63dad1547aa692c1dc4b655b32c26355b5b1d4822f8"):
            raise ValueError(f"Unverified FPR pane at stop {stop}")
        digits = "".join(known.get(mask, "?") for mask in cells(fp, 12, 48))
        if "?" in digits:
            raise ValueError(f"Unknown f12 glyph at stop {stop}")
        return int(digits, 16)


def registers(folder, stop, known, *, stepped=False):
    def word(im, row):
        digits = "".join(known.get(mask, "?") for mask in cells(im, row))
        return None if "?" in digits else int(digits, 16)

    with Image.open(folder/f"registers-{stop}.png") as low, \
            Image.open(folder/f"arguments-{stop}.png") as top:
        box = pc_box(low, stepped=stepped)
        if (low.size != top.size or box != pc_box(top, stepped=stepped) or
                low.crop(box).tobytes() != top.crop(box).tobytes()):
            raise ValueError("Debugger layout or highlighted instruction changed")
        result = {key: word(low, row) for key, row in (("sp", 19), ("ra", 21), ("pc", 22))}
        for i, key in enumerate(("v0", "v1", "a0", "a1", "a2", "a3"), 2):
            result[key] = word(top, i)
        for i in range(6):
            value = word(top, 16+i)
            if value != word(low, 6+i):
                raise ValueError(f"Disagreeing s{i} register panes")
            result[f"s{i}"] = value
        if result["pc"] is None or result["pc"] & 3:
            raise ValueError("Unrecognized PC")
        return result
