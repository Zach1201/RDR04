"""Replay the query consumer from 0031A814 up to the load at 0031A898."""
import json
from struct import pack

from check_segment_box import ROOT, Memory, bits, check, execute_words


def live_capture():
    folder = ROOT / "analysis/scene-q25z68gh"
    first, final = [json.loads((folder / name).read_text())
                    for name in ("first-stop.json", "paused.json")]
    for stop in (first, final):
        context = stop["values"]
        check(context["counter"] == context["counter_end"] == 3594 and
              context["manager"] == 0xDCD0B0, "consumer clock or manager")
    a, b = first["consumer"], final["consumer"]
    check((a["pc"], b["pc"]) == (0x31A814, 0x31A898), "consumer PCs")
    check(a["saved"] == b["saved"] and a["dt"] == b["dt"] and
          a["output"] == b["output"] and len(a["output"]) == 11 and
          a["output"][0] == 0xE56050, "consumer stack, delta or published hit")
    # arguments-1.png: v0=1; s0,s1,s2,s3,s6 select sample 8 of channel 0.
    saved = a["saved"]
    check(saved[:4] == [0x1C2B164, 0x1C2B14C, 0x1C2B0F8, 0] and
          saved[6] == 0x1C2B13C and saved[9] == 0x31A814, "consumer pointers")
    return a, b


def run(invoke=None):
    mem = Memory((ROOT / "analysis/stage2.bin").read_bytes())
    check(mem.read(0x31A5C4, 4) == 0x4480A000, "expected f20=0")
    base = 0x1000

    def replay(state, channel, sample, hit, dt):
        # Relocate the captured s0/s1/s2/s6 pointers into the checked EE fixture.
        original = pack("<34I", *state)
        mem.ram[base:base+136] = original
        mem.write(0x4F7DF0, 4, dt)
        r = [0]*32
        r[2] = hit
        r[16:20] = [base+0x64+9*channel+sample, base+0x54+4*channel, base, 4*channel]
        r[22] = base+0x44+4*channel
        execute_words(mem, r, 0x31A814, (0x31A898,), budget=40)
        result = bytes(mem.ram[base:base+136])
        if invoke:
            args = pack("<4I", channel, sample, hit, dt)
            status, data = invoke("probe_consumer", original, args)
            check(status == 1 and data[0].raw == result and data[1].raw == args,
                  f"consumer channel={channel} sample={sample} hit={hit} dt={dt:08X}")
        return result

    a, b = live_capture()
    check(replay(a["state"], 0, 8, 1, a["dt"]) == pack("<34I", *b["state"]),
          "consumer live state mismatch")
    print("PASS scene-q25z68gh: 136 consumer state bytes at 0031A898")
    for channel in range(4):
        for sample in range(9):
            for hit in (0, 1):
                for dt in (0, 1/60, 1):
                    state = [0]*34
                    state[15:17] = [bits(0.25), bits(0.5)]
                    state[17+channel] = bits(1 if hit else 0)
                    state[21+channel] = 4
                    state[25:] = [0x01000100]*9
                    replay(state, channel, sample, hit, bits(dt))
    if invoke:
        original = pack("<34I", *a["state"])
        for args in ((4, 0, 0, 0), (0, 9, 1, 0), (0, 0, 2, 0), (0, 0, 0, 0x7FC00000)):
            status, data = invoke("probe_consumer", original, pack("<4I", *args))
            check(status == 0 and data[0].raw == original, "invalid consumer changed state")
        print("PASS Windows and emulated ARM64: live hit, 216 consumer cases, 4 rejections")


if __name__ == "__main__":
    run()
