"""Replay the embedded motion producer and step wrapper from frozen PCSX2 stops.

With focused service snapshots, compute the angular-only derived return.
Older captures supply that return to isolate the wrapper.
"""
import argparse
import configparser
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

if __package__:
    from . import check_body_state as replay, check_physics_capture as check
else:
    import check_body_state as replay
    import check_physics_capture as check

cap, trace = check.capture, check.trace
N = replay.COUNT


def seconds(word):
    return struct.unpack("<f", struct.pack("<I", trace.float_bits(word, "seconds")))[0]


def validate_chain(rows, services=False):
    """Only the observed single-body route, with no gaps inside the call."""
    if len(rows) < 5 or any(b["stop"] != a["stop"]+1 for a, b in zip(rows, rows[1:])):
        raise ValueError("Incomplete motion chain")
    start, step, child, *inner, returned, end = rows
    outer = (start, step, child, returned, end)
    if tuple(r["pc"] for r in outer) != cap.MOTION_CHAIN:
        raise ValueError("Wrong motion call order")
    pairs = check.check_pairs(rows)
    obj = trace.address(start["gpr"]["s3"], "motion object")
    body = obj+0x130
    sp = trace.address(start["gpr"]["sp"], "stack")
    trace.address(start["manager"], "manager")
    if (not 0x800000 <= obj <= 0x2000000-0x398 or start["gpr"]["v0"] != body+0x84 or
            step["gpr"]["sp"] != sp or child["gpr"]["sp"] != sp-48 or
            step["link_words"] != [0x0C0FB742, 0x0220202D] or
            child["link_words"] != [0x0060F809, 0] or child["gpr"]["v1"] != cap.DERIVED or
            child["gpr"]["v0"] != 0x513D10 or returned["gpr"]["ra"] != returned["pc"] or
            end["gpr"]["ra"] != end["pc"]):
        raise ValueError("Invalid motion receiver, frame or link")
    params = start["motion_params"]
    if len(params) != 12 or not params[0] or not (params[11] & 255):
        raise ValueError("Inactive or incomplete motion object")
    for i, word in enumerate(params):
        (trace.float_bits if i in (6, 7, 9) else trace.u32)(word, "motion parameter")
    if trace.words(start["motion_body"], "producer")[-1] != 0x513D10:
        raise ValueError("Unexpected motion table")
    for r in rows:
        if any(r[k] != start[k] for k in ("manager", "tick", "cp0_count", "raw_bits",
                                          "dt_bits", "vblank_count", "submission_count")):
            raise ValueError("Clock or manager changed inside motion call")
        if r["gpr"]["s3"] != obj:
            raise ValueError("Motion object changed")
        if r is not start and (
                r["body"] != body or r["body_words"][-1] != 0x513D10 or
                r["body_slots"] != [cap.STEP, cap.DERIVED, 0x49C5B0] or
                r["slot50"] != 0x49C6D0 or trace.u32(r["seed"], "seed") != step["seed"]):
            raise ValueError("Unexpected body, table slots or maintenance seed")
    if (step["f12"] != start["dt_bits"] or seconds(step["f12"]) <= 0 or
            seconds(child["f12"]) <= 0 or step["gpr"]["s1"] != body or
            child["gpr"]["s0"] != body):
        raise ValueError("Wrong time argument or saved receiver")
    if inner or services or any("derived_words" in r for r in rows):
        if not inner:
            raise ValueError("Missing derived service stops")
        extension = start["derived_words"]
        if len(extension) != 8 or any(r["derived_words"] != extension for r in rows):
            raise ValueError("Missing or changing derived parameters")
        expected = [pc for pc, n in ((0x3EFD88, extension[7]), (0x3F0048, extension[6]))
                    if 0 < n <= 0x7FFFFFFF] + [0x3F0120]
        if (len(inner) != 2*len(expected) or
                [a["pc"] for a, b in pairs[:-2]] != expected):
            raise ValueError("Incomplete derived service sequence")
        # On the supported small-angle path the rotation helper returns
        # before any body writes. Reset clears transient fields, so comparing
        # its output alone would miss a change in those fields on entry.
        if expected == [0x3EFD88, 0x3F0120] and inner[1]["body_words"] != inner[2]["body_words"]:
            raise ValueError("Body changed between angular cap and reset")
        # 0049C598..0049C5A8 restores the frame after reset, with no body writes.
        if (inner[-1]["body_words"] != returned["body_words"] or
                any(inner[-1]["gpr"][k] != returned["gpr"][k] for k in ("v0", "v1"))):
            raise ValueError("Unexpected change after reset")
    return outer


def chains(rows, services=False):
    current = []
    for row in rows:
        if not current and row["pc"] in (cap.LOOP, cap.BLANK, cap.SUBMIT, 0x4589F8):
            continue
        current.append(row)
        if row["pc"] == cap.MOTION_CHAIN[-1]:
            yield validate_chain(current, services)
            current = []
    if current:
        raise ValueError("Unfinished motion call or unrelated event")


def timed_steps(a, b, events):
    """001005C8 precedes the clock update. Match the new sample before the next call."""
    steps = []
    fields, submissions = a["vblank_count"], a["submission_count"]
    for row in events:
        pc = row["pc"]
        if pc == cap.BLANK:
            fields = (fields+1) & 0xFFFFFFFF
        if pc == cap.SUBMIT:
            submissions = (submissions+1) & 0xFFFFFFFF
        if (row["vblank_count"], row["submission_count"]) != (fields, submissions):
            raise ValueError("Counter change outside the recorded timing events")
        if pc == cap.STEP:
            if (any(row[k] != b[k] for k in ("tick", "raw_bits", "cp0_count", "dt_bits"))
                    or row["f12"] != row["dt_bits"]):
                raise ValueError("Motion disagrees with the clock at the closing boundary")
            steps.append(row)
    if (fields, submissions) != (b["vblank_count"], b["submission_count"]):
        raise ValueError("Incomplete motion timing events")
    return steps


def jobs_for(chain, integrated=False, prior=None):
    start, step, child, returned, end = chain
    body = start["motion_body"]
    if prior is not None:
        if body != prior:
            raise ValueError("Body changed between consecutive motion calls")
        body = prior
    packet = [start["gpr"]["s3"], step["f12"], child["f12"], step["seed"] if integrated else 0,
              *start["motion_params"], *body]
    if integrated:
        if len(start["derived_words"]) != 8:
            raise ValueError("Missing derived replay inputs")
        packet.extend([0]*(3*N))
        packet.extend(start["derived_words"])
    else:
        packet.extend(returned["body_words"])
        packet.extend([0]*(2*N))
    meta = dict(call=start["stop"], counter=start["tick"], manager=start["manager"],
                body=step["body"], pc=0x3F0120, seed=step["seed"])
    motion = (meta, chain, " ".join(f"{word:08X}" for word in packet)+"\n")
    entry = dict(meta, words=child["body_words"])
    after = dict(meta, words=returned["body_words"])
    return motion, (entry, after, replay.request(entry, after))


def service_jobs(rows):
    pre, calls = [], []
    for entry, result in check.check_pairs(rows):
        pc = entry["pc"]
        if pc not in (*cap.DERIVED_SERVICES, cap.DERIVED):
            continue
        meta = dict(call=entry["stop"], counter=entry["tick"], manager=entry["manager"],
                    body=entry["body"], pc=pc, seed=entry["seed"])
        if pc == cap.DERIVED:
            first = rows[entry["stop"]-rows[0]["stop"]+1]
            packet = [pc, entry["body"], entry["f12"], first["pc"], 0, 0, 0,
                      *entry["body_words"], *entry["derived_words"]]
            pre.append((meta, first["body_words"]+first["derived_words"],
                        " ".join(f"{word:08X}" for word in packet)+"\n"))
        else:
            text = replay.request(dict(meta, words=entry["body_words"]),
                                  dict(meta, words=result["body_words"]))
            calls.append((meta, result["body_words"], text))
    return pre, calls


def run_probe(exe, library, jobs, probe="body"):
    count = {"body": N, "motion": 4*N, "integrated": 4*N+8, "derived": N+8}[probe]
    result = subprocess.run([exe] if probe == "body" else [exe, "--"+probe],
                            input="".join(j[2] for j in jobs), text=True, check=True,
                            stdout=subprocess.PIPE)
    lines = result.stdout.splitlines()
    if len(lines) != len(jobs):
        raise ValueError("Missing native output")
    if library:
        replay.check_arm64(library, jobs, lines, probe=probe)
    output = []
    for (meta, _, _), line in zip(jobs, lines):
        status, *words = line.split()
        if status != "ok" or len(words) != count:
            raise ValueError(f"Native rejection at stop {meta['call']}")
        output.append([trace.u32(int(w, 16), "native") for w in words])
    return output


def integrated_replay(exe, library, cases):
    results = []
    previous = None
    for case in cases:
        start, step, child, returned, end = case
        prior = None
        if (previous and previous["body"] == step["body"] and previous["manager"] == step["manager"]
                and previous["tick"]+1 == step["tick"]):
            prior = results[-1][:N]
        job, _ = jobs_for(case, integrated=True, prior=prior)
        words, = run_probe(exe, library, [job], "integrated")
        diff = offsets(words[N:2*N]+words[4*N:], returned["body_words"]+returned["derived_words"])
        if diff:
            raise ValueError(f"Derived return mismatch at stop {returned['stop']}: offsets {diff}")
        results.append(words[:4*N])
        previous = end
    return results


def offsets(before, after):
    return [4*i for i, (a, b) in enumerate(zip(before, after, strict=True)) if a != b]


def impulse_control(before, xyz):
    """Model just the synthetic driver's three +A8 writes on a private copy."""
    if len(xyz) != 3:
        raise ValueError("Expected three impulse components")
    result = trace.words(before, "impulse control")
    result[42:45] = [trace.float_bits(v, "impulse") for v in xyz]
    return result


def compare(folder, bounds, arm64):
    points = check.verify_plan(folder)
    if points.get(0x468B84) != "":
        raise ValueError("Missing producer breakpoint")
    rows = check.read_stops(folder, points, bounds)
    windows = list(check.intervals(rows, points))
    timed = [timed_steps(a, b, events) for a, b, events, _ in windows]
    services = any(pc in points for pc in cap.DERIVED_SERVICES)
    cases = list(chains(rows, services))
    if not cases:
        raise ValueError("No complete motion chain")
    jobs, controls = zip(*(jobs_for(case, integrated=services) for case in cases))
    with tempfile.TemporaryDirectory() as tmp:
        exe = replay.build(tmp)
        library = replay.build(tmp, arm64=True) if arm64 else None
        motion = (integrated_replay(exe, library, cases) if services else
                  run_probe(exe, library, jobs, "motion"))
        reset = run_probe(exe, library, controls)
        if services:
            pre, calls = service_jobs(rows)
            for group, probe in ((pre, "derived"), (calls, "body")):
                results = run_probe(exe, library, group, probe)
                for (meta, expected, _), actual in zip(group, results):
                    diff = offsets(actual, expected)
                    if diff:
                        raise ValueError(f"{meta['pc']:08X} at stop {meta['call']}: offsets {diff}")
            print(f"Matched {len(pre)} first service entries and {len(calls)} service returns")
    previous = None
    matches = nonzero = 0
    for case, words, baseline in zip(cases, motion, reset):
        start, step, child, returned, end = case
        for name, actual, expected in (
                ("producer", words[2*N:3*N], step),
                ("dispatch", words[3*N:], child),
                ("wrapper", words[:N], end)):
            diff = offsets(actual, expected["body_words"])
            if diff:
                raise ValueError(f"{name} mismatch at stop {expected['stop']}: offsets {diff}")
        matches += baseline == returned["body_words"]
        force = words[2*N+36:2*N+42]
        nonzero += any(w & 0x7FFFFFFF for w in force)
        control = impulse_control(start["motion_body"], (0x3F800000, 0xC0000000, 0x40400000))
        changed = offsets(child["body_words"], returned["body_words"])
        print(f"{start['stop']}..{end['stop']} tick={start['tick']} body={step['body']:08X} "
              f"f12={step['f12']:08X}/{child['f12']:08X} "
              f"derived v0/v1={returned['gpr']['v0']:08X}/{returned['gpr']['v1']:08X} "
              f"step v0/v1={end['gpr']['v0']:08X}/{end['gpr']['v1']:08X} "
              f"derived changed={[hex(x) for x in changed]} "
              f"vs synthetic XYZ={[hex(x) for x in offsets(control, step['body_words'])]}")
        if previous and start["tick"] == previous["tick"]+1:
            elapsed = ((start["cp0_count"]-previous["cp0_count"]) & 0xFFFFFFFF)/294912000
            if not math.isclose(elapsed, seconds(start["raw_bits"]), abs_tol=1e-6):
                raise ValueError("Guest Count disagrees with raw clock")
            print(f"  Since previous observed tick: {elapsed*1000:.5f} ms, "
                  f"fields={(start['vblank_count']-previous['vblank_count']) & 0xFFFFFFFF} "
                  f"submissions={(start['submission_count']-previous['submission_count']) & 0xFFFFFFFF}")
        previous = end
    print(f"{len(cases)} matches at each of three 108-word boundaries; "
          f"{nonzero} nonzero force/torque results; {len(windows)} complete outer intervals")
    for (a, b, events, elapsed), steps in zip(windows, timed):
        print(f"Outer {a['tick']}..{b['tick']}: saved Count {elapsed*1000:.5f} ms, "
              f"raw {seconds(b['raw_bits'])*1000:.6f} ms, dt={b['dt_bits']:08X} "
              f"fields={sum(r['pc'] == cap.BLANK for r in events)} "
              f"submissions={sum(r['pc'] == cap.SUBMIT for r in events)} "
              f"step stops={[r['stop'] for r in steps]}")
    print(f"Reset-only control matched {matches}/{len(cases)} derived outcomes.")
    if services:
        print(f"Matched {len(cases)} independently computed derived returns, "
              "including the eight constraint words. No linear or large-angle path.")
    else:
        print("Wrapper replay used captured child returns; derived integration remains unverified.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--stops", nargs=2, type=int, metavar=("FIRST", "LAST"))
    parser.add_argument("--arm64", action="store_true")
    args = parser.parse_args()
    try:
        compare(args.folder, args.stops, args.arm64)
    except (ValueError, KeyError, TypeError, IndexError, OSError, ImportError,
            configparser.Error, subprocess.CalledProcessError) as exc:
        print(f"INCOMPLETE: {exc}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
