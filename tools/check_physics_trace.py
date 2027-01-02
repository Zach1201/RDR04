#!/usr/bin/env python3
"""Validate a paired, frame-correlated EE physics trace; never launches PCSX2.

Input is a JSON document produced from an isolated PCSX2 debugger run. This
checker deliberately does not infer a schedule from sparse memory snapshots.
It checks trace identity, call/return pairing, body identity, and complete body
word snapshots before the trace is admitted to native replay.
"""
import argparse
import json
import math
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
HOLDER_PC = 0x002B7030
BODY_STEP = 0x003EDD08
BODY_INTEGRATE = 0x003EDE40
BODY_TABLE = 0x0050C868
BODY_WORDS = 0x1B0 // 4
MAX_FRAMES = 10000
MAX_CALLS_PER_FRAME = 256
MAX_EVENTS = 100000


def u32(value, label):
    if type(value) is not int or not 0 <= value <= 0xFFFFFFFF:
        raise ValueError(f"{label}: expected uint32")
    return value


def address(value, label, *, nullable=False):
    value = u32(value, label)
    if (value == 0 and nullable):
        return value
    if value < 0x00100000 or value >= 0x02000000 or value & 3:
        raise ValueError(f"{label}: invalid EE address {value:08X}")
    return value


def float_bits(value, label):
    value = u32(value, label)
    number, = struct.unpack("<f", struct.pack("<I", value))
    if not math.isfinite(number):
        raise ValueError(f"{label}: non-finite float bits {value:08X}")
    return value


def words(value, label):
    if not isinstance(value, list) or len(value) != BODY_WORDS:
        raise ValueError(f"{label}: expected {BODY_WORDS} body words")
    return [u32(word, f"{label}[{index}]") for index, word in enumerate(value)]


def check_call(call, frame, index):
    label = f"frame {frame['frame']} call {index}"
    if not isinstance(call, dict):
        raise ValueError(f"{label}: expected object")
    if u32(call.get("ordinal"), f"{label}.ordinal") != index:
        raise ValueError(f"{label}: call ordinal is not contiguous")
    entry = call.get("entry")
    returned = call.get("return")
    if not isinstance(entry, dict) or not isinstance(returned, dict):
        raise ValueError(f"{label}: paired entry and return observations required")

    entry_pc = address(entry.get("pc"), f"{label}.entry.pc")
    ra = address(entry.get("ra"), f"{label}.entry.ra")
    caller = address(entry.get("caller_pc"), f"{label}.entry.caller_pc")
    if entry_pc != HOLDER_PC or ra != caller + 8:
        raise ValueError(f"{label}: not a linked 002B7030 call (RA must be caller PC + 8)")
    if entry_pc & 3 or caller + 8 > 0xFFFFFFFF:
        raise ValueError(f"{label}: invalid call-site arithmetic")
    if u32(entry.get("tick"), f"{label}.entry.tick") != frame["tick"]:
        raise ValueError(f"{label}: entry tick disagrees with frame boundary")

    holder = address(entry.get("holder"), f"{label}.entry.holder")
    table = address(entry.get("holder_table"), f"{label}.entry.holder_table")
    if table not in (0x00507508, 0x00507198):
        raise ValueError(f"{label}: unsupported observed holder table {table:08X}")
    record = address(entry.get("record"), f"{label}.entry.record", nullable=True)
    obj = address(entry.get("object"), f"{label}.entry.object", nullable=True)
    owner = address(entry.get("owner"), f"{label}.entry.owner", nullable=True)
    body = address(entry.get("body"), f"{label}.entry.body", nullable=True)
    activation_source = u32(entry.get("activation_source"), f"{label}.entry.activation_source")
    if activation_source < 0x00100000 or activation_source >= 0x02000000:
        raise ValueError(f"{label}: invalid activation-state source address")
    activation = u32(entry.get("activation"), f"{label}.entry.activation")
    ready = u32(entry.get("ready"), f"{label}.entry.ready")
    if activation > 0xFF or ready > 0xFF:
        raise ValueError(f"{label}: holder byte outside range")
    body_counter = entry.get("body_counter")
    dt = float_bits(entry.get("dt_bits"), f"{label}.entry.dt_bits")

    before = entry.get("body_words")
    after = returned.get("body_words")
    if body:
        address(body, f"{label}.entry.body", nullable=False)
        body_counter = u32(body_counter, f"{label}.entry.body_counter")
        before = words(before, f"{label}.entry.body_words")
        after = words(after, f"{label}.return.body_words")
        if before[-1] != BODY_TABLE or after[-1] != BODY_TABLE:
            raise ValueError(f"{label}: body table is not the captured 0050C868")
        if before[0x1A8 // 4] != body_counter:
            raise ValueError(f"{label}: entry body counter disagrees with +0x1A8 snapshot")
    elif body_counter is not None or before is not None or after is not None:
        raise ValueError(f"{label}: null body must not carry body counter/state")
    if dt != frame["dt_bits"]:
        raise ValueError(f"{label}: holder clock does not match the frame delta")

    return_pc = address(returned.get("pc"), f"{label}.return.pc")
    if return_pc != ra or u32(returned.get("tick"), f"{label}.return.tick") != frame["tick"]:
        raise ValueError(f"{label}: return did not pair at the same guest tick")
    for key in ("holder", "record", "object", "owner", "body", "holder_table"):
        expected = entry[key]
        actual = address(returned.get(key), f"{label}.return.{key}", nullable=True)
        if actual != expected:
            raise ValueError(f"{label}: {key} changed across the call")
    if u32(returned.get("activation"), f"{label}.return.activation") > 0xFF:
        raise ValueError(f"{label}: returned activation byte outside range")
    if u32(returned.get("ready"), f"{label}.return.ready") != 0:
        raise ValueError(f"{label}: holder ready byte was not cleared")
    for key in ("v0", "v1"):
        u32(returned.get(key), f"{label}.return.{key}")

    services = call.get("services", [])
    if not isinstance(services, list) or len(services) not in ((1, 2) if body else (0,)):
        raise ValueError(f"{label}: invalid service trace")
    for service_index, service in enumerate(services):
        if not isinstance(service, dict):
            raise ValueError(f"{label}: invalid service {service_index}")
        target = address(service.get("target"), f"{label}.service[{service_index}].target")
        if target != (BODY_STEP, BODY_INTEGRATE)[service_index]:
            raise ValueError(f"{label}: unresolved body service target {target:08X}")
        if address(service.get("body"), f"{label}.service[{service_index}].body") != body:
            raise ValueError(f"{label}: service body identity mismatch")
        link = address(service.get("entry_ra"), f"{label}.service[{service_index}].entry_ra")
        if link != (0x2B723C, 0x3EDDD4)[service_index]:
            raise ValueError(f"{label}: unexpected service return address")
        u32(service.get("return_v0"), f"{label}.service[{service_index}].return_v0")
        arg = float_bits(service.get("dt_bits"), f"{label}.service[{service_index}].dt_bits")
        if (service_index == 0 and arg != dt) or (service_index == 1 and not 0 < arg < 0x7F800000):
            raise ValueError(f"{label}: invalid service time argument")
    return holder, body, body_counter


def validate(data):
    if not isinstance(data, dict) or data.get("schema") != "rdr-physics-trace-v1":
        raise ValueError("expected schema rdr-physics-trace-v1")
    env = data.get("environment")
    if not isinstance(env, dict):
        raise ValueError("missing isolated capture environment")
    required = {
        "serial": "SLUS-20500", "crc": "E169BAF8", "profile": "private",
        "muted": True, "memory_cards": False, "save_state_loaded": False,
        "game_data_transferred": False,
    }
    for key, expected in required.items():
        if type(env.get(key)) is not type(expected) or env[key] != expected:
            raise ValueError(f"environment.{key} must be {expected!r}")

    frames = data.get("frames")
    if not isinstance(frames, list) or not frames or len(frames) > MAX_FRAMES:
        raise ValueError(f"frames must contain 1..{MAX_FRAMES} boundaries")
    control = data.get("purpose") == "timing-control"
    closing = data.get("closing_boundary")
    if control:
        if not isinstance(closing, dict) or closing.get("pc") != 0x001005C8 or "calls" in closing:
            raise ValueError("timing control requires an explicit closing boundary without calls")
        # Inspect the final endpoint without treating it as another covered interval.
        frames = [*frames, dict(closing, frame=closing.get("tick"), boundary_pc=closing["pc"])]
    last_frame = last_tick = last_cp0 = last_vblank = last_submit = None
    deltas = []
    seen_events = 0
    calls_seen = []
    for position, frame in enumerate(frames):
        if not isinstance(frame, dict):
            raise ValueError(f"frame {position}: expected object")
        frame_id = u32(frame.get("frame"), f"frame[{position}].frame")
        tick = u32(frame.get("tick"), f"frame[{position}].tick")
        cp0 = u32(frame.get("cp0_count"), f"frame[{position}].cp0_count")
        vblank = u32(frame.get("vblank_count"), f"frame[{position}].vblank_count")
        submit = u32(frame.get("submission_count"), f"frame[{position}].submission_count")
        dt = float_bits(frame.get("dt_bits"), f"frame[{position}].dt_bits")
        if control and (frame_id != tick or not 0 < dt < 0x7F800000):
            raise ValueError("timing control requires matching tick and positive delta")
        if address(frame.get("boundary_pc"), f"frame[{position}].boundary_pc") != 0x001005C8:
            raise ValueError(f"frame {position}: missing 001005C8 boundary")
        if last_frame is not None:
            if frame_id != last_frame + 1 or tick != last_tick + 1:
                raise ValueError(f"frame {position}: missing frame boundary or tick skipped/regressed")
            # Field/submission deltas can vary even for adjacent outer calls.
            deltas.append({
                "frame": frame_id-last_frame, "tick": tick-last_tick,
                "cp0_count": (cp0-last_cp0) & 0xFFFFFFFF,
                "vblanks": (vblank-last_vblank) & 0xFFFFFFFF,
                "submissions": (submit-last_submit) & 0xFFFFFFFF,
            })
        last_frame, last_tick, last_cp0, last_vblank, last_submit = (
            frame_id, tick, cp0, vblank, submit)
        if control and position == len(frames)-1:
            break
        calls = frame.get("calls")
        if control and calls != []:
            raise ValueError("timing control cannot contain holder calls")
        if not isinstance(calls, list) or len(calls) > MAX_CALLS_PER_FRAME:
            raise ValueError(f"frame {frame_id}: invalid or oversized holder list")
        for index, call in enumerate(calls):
            calls_seen.append(check_call(call, frame, index))
            seen_events += 1
            if seen_events > MAX_EVENTS:
                raise ValueError("physics trace event cap exceeded")
    return {"frames": len(frames), "holder_calls": seen_events,
            "distinct_holders": len({h for h, _, _ in calls_seen}),
            "distinct_bodies": len({b for _, b, _ in calls_seen if b}),
            "deltas": deltas}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, help="bounded JSON trace produced by the isolated debugger capture")
    args = parser.parse_args(argv)
    try:
        if args.capture.stat().st_size > 64*1024*1024:
            raise ValueError("trace exceeds 64 MiB input budget")
        data = json.loads(args.capture.read_text(encoding="utf-8"))
        summary = validate(data)
    except (OSError, json.JSONDecodeError, ValueError) as exc:
        print(f"INCOMPLETE: {exc}", file=sys.stderr)
        return 2
    print(f"PASS {summary['frames']} frame boundaries; {summary['holder_calls']} paired holder calls; "
          f"{summary['distinct_holders']} holders; {summary['distinct_bodies']} bodies")
    for left, delta in enumerate(summary["deltas"]):
        print(f"  frame[{left}] -> frame[{left+1}]: {delta}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
