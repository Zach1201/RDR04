"""Synthetic debugger events only; no VM, private images or game files."""
import copy
import json
from pathlib import Path
import struct
import tempfile
import unittest
from PIL import Image

from tools import capture_physics as cap, check_physics_capture as check, check_motion_capture as motion


def boundary(tick):
    bits, = struct.unpack("<I", struct.pack("<f", 1/30))
    return dict(pc=cap.LOOP, tick=tick, cp0_count=(tick*9830400-1) & 0xffffffff,
                raw_bits=bits, dt_bits=bits, vblank_count=tick*2, submission_count=tick)


def holder_pair():
    addr, sp, ra = 0xD00000, 0x1F00000, 0x400008
    holder = [0]*35 + [0x507508]
    return [
        dict(stop=1, pc=cap.HOLDER, tick=20, gpr=dict(ra=ra, a0=addr, sp=sp),
             holder=addr, holder_words=holder, link_words=[0x0040F809, 0]),
        dict(stop=2, pc=0x2B723C, tick=20, gpr=dict(sp=sp-32, a0=0, s0=addr),
             holder=addr, holder_words=holder.copy()),
        dict(stop=3, pc=cap.EXIT, tick=20, gpr=dict(ra=ra)),
        dict(stop=4, pc=ra, tick=20, gpr=dict(sp=sp, v0=1, v1=0), holder=addr,
             holder_words=holder.copy(), returned_from=cap.HOLDER),
    ]


def body_pair(partial=False, skip=False):
    addr, sp = 0xD00000, 0x1F00000
    pc, ra, child_ra = ((cap.PARTIAL, 0x45692C, 0x3EE360) if partial else
                        (cap.STEP, 0x456E28, 0x3EDDD4))
    child_sp = sp - (112 if partial else 48)
    def row(at, **kwargs):
        return dict(pc=at, tick=20, body=addr, body_words=[0]*107 + [0x50C868], **kwargs)
    rows = [row(pc, gpr=dict(a0=addr, sp=sp, ra=ra), link_words=[0x0C000000 | (pc >> 2), 0])]
    if skip:
        rows.append(row(child_ra, gpr=dict(sp=child_sp, a0=addr)))
    else:
        rows.extend([row(cap.INTEGRATE, gpr=dict(a0=addr, sp=child_sp, ra=child_ra),
                         link_words=[0x0060F809, 0]),
                     row(child_ra, gpr=dict(sp=child_sp, v0=0, v1=0), returned_from=cap.INTEGRATE)])
    rows.append(row(ra, gpr=dict(sp=sp, v0=3, v1=5), returned_from=pc))
    return [dict(item, stop=i) for i, item in enumerate(rows, 1)]


def motion_chain(services=False):
    rows = body_pair()
    obj = rows[0]["body"]-0x130
    addr = obj+0x130
    sp = rows[0]["gpr"]["sp"]
    rows[0]["gpr"].update(ra=0x468CFC, s1=addr)
    rows[0]["link_words"][1] = 0x0220202D
    rows[1]["pc"] = rows[2]["returned_from"] = cap.DERIVED
    rows[1]["gpr"].update(v0=0x513D10, v1=cap.DERIVED, s0=addr)
    rows[2]["gpr"]["ra"] = rows[2]["pc"]
    rows[3]["gpr"]["ra"] = rows[3]["pc"] = 0x468CFC
    start = dict(pc=0x468B84, gpr=dict(sp=sp, v0=addr+0x84),
                 motion_body=[0]*107+[0x513D10], motion_params=[1]+[0]*10+[1])
    if services:
        reset = copy.deepcopy(rows[1])
        reset.update(pc=0x3F0120, link_words=[0x0C0FC048, 0x0200202D])
        reset["gpr"].update(ra=0x49C598, sp=sp-48-224)
        result = copy.deepcopy(rows[2])
        result.update(pc=0x49C598, returned_from=reset["pc"])
        result["gpr"].update(sp=sp-48-224, ra=0x49C598)
        rows[2:2] = [reset, result]
    for row in rows:
        row["body_words"][-1] = 0x513D10
        row.update(body_slots=[cap.STEP, cap.DERIVED, 0x49C5B0], slot50=0x49C6D0, seed=5)
    for i, row in enumerate([start, *rows], 1):
        row["gpr"]["s3"] = obj
        row.update(stop=i, manager=0xE00000, **{k: v for k, v in boundary(20).items() if k != "pc"})
        if row["pc"] in cap.BODY:
            row["f12"] = row["dt_bits"]
        if services:
            row["derived_words"] = [0]*8
    return [start, *rows]


class PhysicsCaptureTests(unittest.TestCase):
    def test_require_one_reviewed_pc_marker(self):
        with Image.new("RGB", (1200, 568)) as im:
            for y in (341, 359, 340):
                im.paste(0, (0, 0, *im.size))
                lo, hi = (338, 355) if y == 341 else (355, 373)
                im.paste((0, 88, 208), (1040, lo, 1041, hi))
                im.paste((0, 255, 0), (1032, y, 1033, y+8))
                if y == 340:
                    with self.assertRaises(ValueError):
                        check.physics_panes.pc_box(im)
                else:
                    self.assertEqual(check.physics_panes.pc_box(im), (1060, y-4, 1140, y+14))
                    im.paste((0, 255, 0), (1032, 411, 1033, 419))
                    self.assertEqual(check.physics_panes.pc_box(im), (1060, y-4, 1140, y+14))
                    im.putpixel((1040, 400), (0, 88, 208))
                    with self.assertRaises(ValueError):
                        check.physics_panes.pc_box(im)
                    im.putpixel((1040, 400), (0, 0, 0))
                    im.paste(0, (1032, y, 1033, y+8))
                    with self.assertRaises(ValueError):
                        check.physics_panes.pc_box(im)
                    self.assertEqual(check.physics_panes.pc_box(im, stepped=True),
                                     (1060, y-4, 1140, y+14))

    def test_select_contiguous_original_ordinals_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"stops.jsonl"
            rows = [dict(stop=i, context=0x505430) for i in range(1, 6)]
            rows[1]["error"] = "unverified"
            path.write_text("".join(json.dumps(r)+"\n" for r in rows))
            self.assertEqual(list(check.selected_stops(path, (3, 5))), rows[2:])
            for bounds in (None, (1, 3), (0, 1), (3, 6), (4, 3), (2, 97)):
                with self.assertRaises(ValueError):
                    list(check.selected_stops(path, bounds))
            del rows[3]
            path.write_text("".join(json.dumps(r)+"\n" for r in rows))
            with self.assertRaisesRegex(ValueError, "gap"):
                list(check.selected_stops(path, (3, 4)))

    def test_motion_requires_object_argument_clock_and_complete_pairs(self):
        rows = motion_chain()
        case, = motion.chains(rows)
        job, _ = motion.jobs_for(case)
        self.assertEqual(len(job[2].split()), 448)
        for i in range(5):
            with self.assertRaises(ValueError):
                list(motion.chains(rows[:i]+rows[i+1:]))
        for i, key in ((0, "dt_bits"), (1, "f12"), (2, "f12"), (3, "seed"),
                       (4, "slot50"), (2, "vblank_count")):
            changed = copy.deepcopy(rows)
            changed[i][key] = 0
            with self.assertRaises(ValueError):
                motion.validate_chain(changed)
        rows[0]["gpr"]["s3"] += 4
        with self.assertRaises(ValueError):
            motion.validate_chain(rows)

    def test_motion_uses_new_clock_and_in_order_display_counters(self):
        a, b = boundary(19), boundary(20)
        a["dt_bits"] = a["raw_bits"] = 0x3DCCCCCD
        step = dict(b, pc=cap.STEP, f12=b["dt_bits"], vblank_count=38, submission_count=19)
        events = [step, dict(step, pc=cap.BLANK, vblank_count=39),
                  dict(step, pc=cap.BLANK, vblank_count=40), dict(b, pc=cap.SUBMIT)]
        self.assertEqual(motion.timed_steps(a, b, events), [step])
        for key in ("tick", "cp0_count", "raw_bits", "dt_bits", "f12",
                    "vblank_count", "submission_count"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                motion.timed_steps(a, b, [dict(step, **{key: step[key]+1}), *events[1:]])
        with self.assertRaises(ValueError):
            motion.timed_steps(a, b, events[:-1])

    def test_motion_services_require_observed_entries_and_counts(self):
        rows = motion_chain(True)
        self.assertEqual(len(motion.validate_chain(rows, True)), 5)
        for row in rows:
            row["derived_words"][6] = 1
        with self.assertRaisesRegex(ValueError, "service sequence"):
            motion.validate_chain(rows, True)
        rows[3]["gpr"]["sp"] += 16
        with self.assertRaisesRegex(ValueError, "derived service"):
            check.check_pairs(rows)
        points = {int(bp["OFFSET"], 16): bp["CONDITION"] for bp in
                  cap.breakpoints({}, 999900, 2, play=True, motion=True)}
        self.assertNotIn(0x2BB6A4, points)
        self.assertEqual(points[cap.HOLDER], "")
        self.assertIn("0x01495188", points[cap.LOOP])
        for pc, ra in cap.DERIVED_SERVICES.items():
            self.assertEqual(points[pc], f"ra==0x{ra:X}")
            self.assertEqual(points[ra], "")

    def test_integrated_packet_has_no_captured_child_output(self):
        case, = motion.chains(motion_chain(True), True)
        case[3]["body_words"][0] = 0xDEADBEEF
        job, _ = motion.jobs_for(case, True)
        self.assertEqual(len(job[2].split()), 456)
        self.assertNotIn("DEADBEEF", job[2])
        with self.assertRaisesRegex(ValueError, "between consecutive"):
            motion.jobs_for(case, True, [0]*108)

    def test_reset_cannot_hide_a_changed_angular_transient(self):
        rows = motion_chain(True)
        cap_call, cap_return = copy.deepcopy(rows[3:5])
        cap_call.update(pc=0x3EFD88, link_words=[0x0C0FBF62, 0x0200202D])
        cap_call["gpr"]["ra"] = 0x49C2C0
        cap_return.update(pc=0x49C2C0, returned_from=0x3EFD88)
        cap_return["gpr"]["ra"] = cap_return["pc"]
        rows[3:3] = [cap_call, cap_return]
        for i, row in enumerate(rows, 1):
            row["stop"] = i
            row["derived_words"][7] = 1
        motion.validate_chain(rows, True)
        rows[5]["body_words"][0xCC//4] = 0x3F800000
        with self.assertRaisesRegex(ValueError, "between angular cap and reset"):
            motion.validate_chain(rows, True)

    def test_watch_keeps_holders_and_array_route(self):
        points = {int(bp["OFFSET"], 16): bp["CONDITION"] for bp in
                  cap.breakpoints({}, 999900, 2, play=True, watch=True)}
        for pc in (cap.HOLDER, cap.EXIT, cap.PARTIAL, 0x2B723C, 0x468D6C, 0x468D8C):
            self.assertEqual(points[pc], "")
        self.assertNotIn(0x468CFC, points)
        self.assertEqual(points[cap.STEP], "ra!=0x468CFC")
        for pc in (cap.DERIVED, cap.INTEGRATE, 0x3EDDD4):
            self.assertIn("[sp+0x18]!=0x468CFC", points[pc])
        self.assertTrue(all(pc in points for pc in cap.OWNER))
        self.assertIn("ra==0x46EB80", points[0x46EBA4])

    def test_array_force_requires_same_item_and_exact_step_input(self):
        body = [0]*107+[0x50C868]
        reg = dict(sp=0x1F00000, a1=0x1F00010, a0=0xD00040, s0=4, s2=1, s3=0xE02000)
        row = dict(boundary(7), pc=0x468D6C, gpr=reg, stop=1, manager=0xE00000, enabled=1,
                   motion_body=body, array_header=[0xD01000, 2], array_item=0xD00000,
                   force_xy=[0, 0xC11CCCCD])
        step = dict(boundary(7), pc=cap.STEP, stop=2, manager=row["manager"], f12=row["dt_bits"],
                    gpr=dict(reg, ra=0x468D8C), link_words=[0x0C0FB742, 0x24840040],
                    body=reg["a0"], body_words=body.copy())
        step["body_words"][37] = 0xC11CCCCD
        self.assertIn("index=1", check.array_force(row, step))
        for key in ("array_item", "enabled", "stop"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                check.array_force(dict(row, **{key: 0}), step)
        for index in (37, 38, 42):
            changed = copy.deepcopy(step)
            changed["body_words"][index] += 1
            with self.assertRaisesRegex(ValueError, "producer result"):
                check.array_force(row, changed)

    def test_walk_group_comparison_requires_matching_addresses_and_pool(self):
        body = dict(index=0, group=3, record="00D00000", holder="00D00020", embedded=True,
                    object="00E00000", holder_table="00507508", slot0c="002B7030",
                    body="00D000C0", body_table="0050C868", body_slots={
                        "0C": "003ED490", "10": "003ED4B8", "20": "003EDD08",
                        "24": "003EDE40", "28": "003EEA88"})
        state = dict(manager="00C00000", base="00D00000", heads="00C01000",
                     capacity=10, groups=12, linked=1, examples=[body])
        rows = [dict(tick=1, records=state),
                dict(tick=7, records=dict(state, examples=[dict(body, group=4)])),
                dict(tick=8, records=dict(state, examples=[dict(body, object="00E00100")])),
                dict(tick=9, records=dict(state, heads="00C02000",
                                          examples=[dict(body, object="00E00100", group=4)]))]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"walks.jsonl"
            def audit():
                path.write_text("".join(json.dumps(r)+"\n" for r in rows))
                return check.walk_summary(path)
            counts, changes = audit()
            self.assertEqual(counts[0xC00000, 1], 4)
            self.assertEqual(changes[0xC00000], 1)
            body["body"] = "00D000C4"
            with self.assertRaisesRegex(ValueError, "binding"):
                audit()

    def test_owner_replacement_requires_both_links_and_published_key(self):
        manager, obj, holder, matrix = 0xD00000, 0xD02000, 0xE01000, 0xE00000
        rows = []
        for i, pc in enumerate(cap.OWNER):
            reg = dict(sp=0x1F00000, s0=matrix, s1=0xE02000, s2=0xE03000, a0=manager,
                       ra=0x46EB34 if i == 1 else 0x46EB80, v0=17)
            row = dict(gpr=reg, pc=pc, stop=i+1, manager=manager, tick=25, cp0_count=200,
                       owner_entry=[17, obj, holder if i >= 2 else 0]+[0]*17,
                       owner_object=[0x507150, 0, 0xFFFF if i in (1, 2) else 17]+[0]*14+
                                    ([26, 1] if i else [0, 0x10000]),
                       owner_holder=[obj, 0xFFFF if i == 2 else 17, 0, 0, matrix]+[0]*30+[0x507508])
            if i in (0, 2):
                reg["v0"] = 0x2B3268 if not i else 0x2B3110
                row.update(owner_method=reg["v0"], owner_table=0x5071C8,
                           owner_link=[0x0040F809, 0x8E250008 if i else 0x8E250000])
            example = dict(index=2, group=43, record="00D12000", object="00D02000",
                           holder="00E01000" if i else "00D12020",
                           body="00000000" if i else "00D120C0", embedded=not i,
                           holder_table="00507508", slot0c="002B7030")
            if not i:
                example["body_words"] = [0]*107+[0x50C868]
            free = i in (1, 2)
            pool = dict(regular_keys={} if free else {"17": 2}, capacity=32, used=3-int(free),
                        free_head=2 if free else 1)
            row["records"] = dict(manager="00D00000", base="00D11A80", capacity=8,
                                  pool=pool, examples=[] if free else [example])
            rows.append(row)
        self.assertIn("body=00D120C0->00000000", check.owner_replacement(rows))
        for i, name, key in ((0, "owner_link", 1), (1, "owner_object", 17), (2, "gpr", "v0"),
                             (3, "gpr", "ra"), (4, "owner_entry", 0), (4, "owner_holder", 3)):
            changed = copy.deepcopy(rows)
            changed[i][name][key] += 4
            with self.subTest(i=i, name=name), self.assertRaises(ValueError):
                check.owner_replacement(changed)
        with self.assertRaises(ValueError):
            check.owner_replacement(rows[:-1])
        for i, field in ((1, "free_head"), (2, "used"), (3, "free_head")):
            changed = copy.deepcopy(rows)
            changed[i]["records"]["pool"][field] += 1
            with self.assertRaisesRegex(ValueError, "pool state"):
                check.owner_replacement(changed)

    def test_impulse_control_is_an_independent_copy(self):
        before = [0]*108
        after = motion.impulse_control(before, (0x3F800000, 0xC0000000, 0x40400000))
        self.assertEqual(motion.offsets(before, after), [0xA8, 0xAC, 0xB0])
        self.assertFalse(any(before))
        with self.assertRaises(ValueError):
            motion.impulse_control(before, (0, 0, 0x7F800000))

    def test_binding_requires_direct_receiver_links(self):
        record = 0xD00000
        holder = [0]*36
        holder[:5] = [0xE00000, 127, 0, record+0xC0, record+0x120]
        holder[27], holder[35] = record+0x270, 0x507508
        row = dict(pc=0x2BB6A4, binding_holder=holder, binding_body=[0]*107+[0x50C868],
                   binding_record=[0]*5+[record+0x20, 0, 0],
                   gpr=dict(ra=0x2BB6A4, s5=record, s2=record+0xC0, s4=record+0x270, s3=127))
        self.assertIn("body=00D000C0", check.check_binding(row))
        self.assertEqual(check.check_pairs([row]), [])
        row.update(manager=0xE01000, records=dict(
            manager="00E01000", base="00D00000", capacity=4, linked=0, examples=[],
            pool=dict(capacity=150, free_head=1, group1_head=2)))
        self.assertIn("index=0 free=1 group1=2 regular=0", check.check_binding(row))
        for name in ("free_head", "group1_head"):
            changed = copy.deepcopy(row)
            changed["records"]["pool"][name] = 0
            with self.assertRaisesRegex(ValueError, "pool head"):
                check.check_binding(changed)
        for field, index in (("binding_body", -1), ("binding_record", 5),
                             ("binding_holder", 3), ("binding_holder", 27), ("binding_holder", 1)):
            changed = copy.deepcopy(row)
            changed[field][index] = 0
            with self.assertRaisesRegex(ValueError, "embedded binding"):
                check.check_binding(changed)

    def test_controller_trigger_is_separate_from_physics(self):
        points = cap.breakpoints({}, 50, 3, play=True)
        conditions = {int(bp["OFFSET"], 16): bp["CONDITION"] for bp in points}
        self.assertIn("0x0073B8FC", conditions[cap.LOOP])
        for pc in (cap.HOLDER, cap.EXIT, *cap.BODY, *cap.RETURNS):
            self.assertEqual(conditions[pc], "")
        self.assertEqual(len(points), len(conditions))

    def test_clock_without_loop_is_not_an_empty_frame(self):
        rows = [dict(boundary(i), pc=cap.SUBMIT) for i in range(3)]
        with self.assertRaisesRegex(ValueError, "No complete"):
            check.control_trace(list(check.intervals(rows, {})))

    def test_closing_boundary_is_not_an_extra_interval(self):
        rows = [boundary(i) for i in range(4)]
        data = check.control_trace(list(check.intervals(rows, {cap.LOOP: ""})))
        self.assertEqual(len(data["frames"]), 3)
        original = copy.deepcopy(data)
        summary = check.trace.validate(data)
        self.assertEqual(data, original)
        self.assertEqual([d["cp0_count"] for d in summary["deltas"]], [9830400]*3)
        data["closing_boundary"]["calls"] = []
        with self.assertRaisesRegex(ValueError, "closing boundary"):
            check.trace.validate(data)

    def test_reject_gap_and_wrong_guest_delta(self):
        for end in (boundary(2), dict(boundary(1), raw_bits=0)):
            with self.assertRaises(ValueError):
                list(check.intervals([boundary(0), end], {}))

    def test_require_enabled_field_and_submission_stops(self):
        points = {cap.BLANK: "", cap.SUBMIT: ""}
        rows = [boundary(0), dict(pc=cap.BLANK, vblank_count=1),
                dict(pc=cap.BLANK, vblank_count=2),
                dict(pc=cap.SUBMIT, submission_count=1), boundary(1)]
        self.assertEqual(len(list(check.intervals(rows, points))), 1)
        for i in (1, 2, 3):
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                list(check.intervals(rows[:i]+rows[i+1:], points))

    def test_refuse_empty_export_with_holder_or_body_stops(self):
        for pc in (cap.HOLDER, *cap.BODY):
            rows = [boundary(0), dict(pc=pc), boundary(1)]
            with self.assertRaisesRegex(ValueError, "manual review"):
                check.control_trace(list(check.intervals(rows, {})))

    def test_require_actual_return_and_link(self):
        self.assertEqual(len(check.check_pairs(holder_pair())), 1)
        for changes in ({"link_words": [0, 0]}, {"holder": 0xD00010}):
            rows = holder_pair()
            rows[0].update(changes)
            with self.assertRaises(ValueError):
                check.check_pairs(rows)
        for i in range(4):
            rows = holder_pair()
            del rows[i]
            with self.assertRaises(ValueError):
                check.check_pairs(rows)

    def test_branch_joins_are_not_child_calls(self):
        self.assertEqual(len(check.check_pairs(body_pair(skip=True))), 1)
        rows = body_pair(skip=True)
        rows[1]["body_words"][9] = 4
        with self.assertRaisesRegex(ValueError, "Changed body"):
            check.check_pairs(rows)
        rows = holder_pair()
        rows[1]["gpr"]["a0"] = 0xD00000
        with self.assertRaisesRegex(ValueError, "null body"):
            check.check_pairs(rows)
        with self.assertRaises(ValueError):
            check.check_pairs(body_pair(partial=True, skip=True))

    def test_nested_service_receiver_and_return(self):
        for partial in (True, False):
            rows = body_pair(partial)
            self.assertEqual(len(check.check_pairs(rows)), 2)
            with self.assertRaisesRegex(ValueError, "Missing child"):
                check.check_pairs([rows[0], rows[-1]])
            rows[1]["body"] = rows[1]["gpr"]["a0"] = 0xD01000
            with self.assertRaisesRegex(ValueError, "nested service"):
                check.check_pairs(rows)

    def test_return_identity(self):
        for key in ("sp", "v0", "v1"):
            rows = holder_pair()
            rows[-1]["gpr"][key] = None
            with self.assertRaises(ValueError):
                check.check_pairs(rows)


if __name__ == "__main__":
    unittest.main()
