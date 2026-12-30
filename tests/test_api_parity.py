"""Offline tests for deterministic API parity case generation and diagnostics."""
import sys
from pathlib import Path
import unittest

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))

from check_api_parity import (  # noqa: E402
    MAX_EXTENDED_STEPS,
    generate_extended_queries,
    generate_extended_steps,
    require_bytes_equal,
    require_equal,
)


class ExtendedCaseTests(unittest.TestCase):
    def test_packet_sequence_is_bounded_legal_and_tracks_repeated_transitions(self):
        steps = list(generate_extended_steps(64, 0x7777))
        self.assertEqual(len(steps), MAX_EXTENDED_STEPS)
        self.assertEqual([step[2] for step in steps],
                         [4, 4, 8, 8, 20, 20, 0, 4, 20, 8])
        self.assertEqual([step[4:] for step in steps], [
            (0x0000, 0x7777), (0x0000, 0x0000),
            (0x1234, 0x0000), (0x1234, 0x1234),
            (0xabcd, 0x1234), (0xabcd, 0xabcd),
            (0x0000, 0x0000), (0x55aa, 0x0000),
            (0x55aa, 0x55aa), (0x0001, 0x55aa),
        ])
        for _label, packet, size, _frame, current, _previous in steps:
            self.assertEqual(len(packet), size if size else 4)
            if size:
                self.assertIn((size, packet[1]),
                              ((4, 0x41), (8, 0x73), (20, 0x79)))
                decoded_mask = int.from_bytes(packet[2:4], "big") ^ 0xffff
                self.assertEqual(decoded_mask, current)

    def test_empty_packet_resets_history_and_following_step_recovers(self):
        steps = list(generate_extended_steps(5, 0x00fe))
        empty = steps[6]
        recovered = steps[7]
        self.assertEqual(empty[3:], (12, 0, 0))
        self.assertEqual(recovered[3:], (13, 0x55aa, 0))

    def test_query_generator_covers_expected_results_and_post_error_recovery(self):
        cases = generate_extended_queries()
        self.assertEqual(len(cases), 6)
        self.assertEqual([case[3] for case in cases], [1, 0, -1, 1, 1, 0])
        self.assertEqual(cases[2][0], "budget error")
        self.assertEqual(cases[3][0], "hit after budget error")
        self.assertEqual(cases[0][4], cases[3][4])
        self.assertIsNone(cases[1][4])


class MismatchDiagnosticTests(unittest.TestCase):
    def test_value_mismatch_identifies_case_and_values(self):
        with self.assertRaisesRegex(ValueError,
                                    r"step 9 ARM status: expected 1, got -1"):
            require_equal(-1, 1, "step 9 ARM status")

    def test_byte_mismatch_reports_first_offset_and_lengths(self):
        with self.assertRaisesRegex(
                ValueError,
                r"frame 3 stats: first byte mismatch at offset 2: "
                r"actual 0xff, expected 0x03; lengths 4 vs 4"):
            require_bytes_equal(b"\x01\x02\xff\x04", b"\x01\x02\x03\x04",
                                "frame 3 stats")

    def test_byte_length_mismatch_reports_end_offset(self):
        with self.assertRaisesRegex(
                ValueError,
                r"query output: first byte mismatch at offset 2: "
                r"actual <end>, expected 0x03; lengths 2 vs 3"):
            require_bytes_equal(b"\x01\x02", b"\x01\x02\x03", "query output")


if __name__ == "__main__":
    unittest.main()
