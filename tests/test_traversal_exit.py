"""Synthetic register and stack consistency checks; no game data required."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_traversal_exit import verify_branch


SP, CURRENT, PREVIOUS = 0x1f7f550, 0x120000, 0x110000


def sample(branch):
    flag = int(branch != "control-zero")
    pc, candidate, v0, result = {
        "repeat-current": (0x2ace94, CURRENT, CURRENT, 0),
        "repeat-previous": (0x2acea4, PREVIOUS, flag, 0),
        "retained-one": (0x2ace90, 0, 0, 1),
        "control-zero": (0x2ace90, 0, 0, 0),
    }[branch]
    before = [pc, SP, 0x2ace8c, PREVIOUS, candidate, v0, CURRENT]
    after = [0x2aceb8, *before[1:5], result, CURRENT]
    stop = dict(values=dict(counter=40, counter_end=40), traversal_mode="open",
                traversal_counters=[1, 2, 3, 4, 5], control_after=35,
                traversal_stacks={"01F7F5A0": dict(helper_sp=SP, words=[0]*32)},
                exit_windows={f"{SP:08X}": dict(current=CURRENT, retained=flag, saved_ra=0x2bf52c)})
    return before, after, stop, deepcopy(stop)


class TraversalExitTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "win32", "Windows debugger recorder")
    def test_stack_scan_covers_deeper_frame_with_bounded_reads(self):
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "analysis"))
        from pcsx2_scene import traversal_windows
        sp = 0x1f7f380
        memory = {sp+0x84: CURRENT, sp+0x88: 1, sp+0x108: 0x2bf52c}
        calls = []

        class Fake:
            def read_ee(self, fields):
                calls.append(len(fields))
                return [memory.get(addr, 0) for op, addr in fields]

        self.assertEqual(traversal_windows(Fake()), {
            "01F7F380": dict(current=CURRENT, retained=1, saved_ra=0x2bf52c)})
        self.assertEqual(calls, [128]*8)

    def test_all_branches_and_distinct_fallback(self):
        for branch in ("repeat-current", "repeat-previous", "retained-one", "control-zero"):
            with self.subTest(branch=branch):
                args = sample(branch)
                self.assertEqual(verify_branch(branch, *args)[0], 40)
                with self.assertRaises(ValueError):
                    verify_branch("control-zero" if branch == "retained-one" else "retained-one", *args)

    def test_endpoint_shortcut_requires_inclusion_success(self):
        before, after, first, last = sample("retained-one")
        before[2] = after[2] = 0x2ace68
        with self.assertRaises(ValueError):
            verify_branch("retained-one", before, after, first, last)
        before[5] = 1
        verify_branch("retained-one", before, after, first, last)

    def test_repeat_previous_excludes_current_equality(self):
        before, after, first, last = sample("repeat-previous")
        before[3] = before[4] = after[3] = after[4] = CURRENT
        with self.assertRaises(ValueError):
            verify_branch("repeat-previous", before, after, first, last)

    def test_rejects_mismatched_registers_and_pc(self):
        for index in range(7):
            with self.subTest(index=index):
                args = sample("repeat-current")
                args[1][index] ^= 0x10
                with self.assertRaises(ValueError):
                    verify_branch("repeat-current", *args)

    def test_rejects_different_visit_even_with_identical_tick(self):
        args = sample("repeat-previous")
        args[3]["traversal_counters"][1] += 1
        with self.assertRaises(ValueError):
            verify_branch("repeat-previous", *args)

    def test_rejects_changed_stack_and_unstable_clock(self):
        args = sample("retained-one")
        args[3]["traversal_stacks"]["01F7F5A0"]["words"][0] = 1
        with self.assertRaises(ValueError):
            verify_branch("retained-one", *args)
        args = sample("control-zero")
        args[3]["values"]["counter_end"] = 41
        with self.assertRaises(ValueError):
            verify_branch("control-zero", *args)

    def test_fallback_requires_real_threshold(self):
        for threshold in (None, 0, 41):
            args = sample("control-zero")
            args[2]["control_after"] = args[3]["control_after"] = threshold
            with self.assertRaises(ValueError):
                verify_branch("control-zero", *args)
