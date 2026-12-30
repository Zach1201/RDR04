"""Offline tests for bounded, read-only descriptor-head observations."""
import sys
import unittest
from pathlib import Path

ANALYSIS = Path(__file__).resolve().parents[1] / "analysis"
sys.path.insert(0, str(ANALYSIS))

import pcsx2_manual as manual  # noqa: E402


MANAGER = 0x100000
CAPACITY = 6
HEADS = 0x500000
COUNT = 2
HEADER_FIELDS = [(2, 0x4F7E0C), (2, 0x4F80AC), (2, MANAGER+0x84),
                 (1, MANAGER+0xDC), (2, MANAGER+0xE0), (1, 0x79F894)]


class FakeEE:
    def __init__(self):
        self.memory = {
            0x4F7E0C: 123, 0x4F80AC: MANAGER, MANAGER+0x84: 0x5071C8,
            MANAGER+0xDC: CAPACITY, MANAGER+0xE0: HEADS, 0x79F894: COUNT,
            0x79F898: 2, 0x79F89C: 4,
        }
        self.memory.update({HEADS+20+2*slot: 100+slot for slot in range(5)})
        self.memory.update({HEADS+40+2*slot: 200+slot for slot in range(5)})
        self.calls = []
        self.header_calls = 0
        self.header_change = None
        self.mutate_after_read = None

    def read_ee(self, fields):
        self.calls.append(tuple(fields))
        if len(fields) > manual.READ_BATCH:
            raise AssertionError("read exceeded batch bound")
        if fields == HEADER_FIELDS:
            self.header_calls += 1
        result = tuple(self.memory.get(address, 0) for _op, address in fields)
        if self.mutate_after_read is not None and any(
                address == self.mutate_after_read for _op, address in fields):
            self.memory[self.mutate_after_read] += 1
            self.mutate_after_read = None
        if fields == HEADER_FIELDS and self.header_calls == 2 and self.header_change:
            result = tuple(self.header_change.get(address, value)
                           for (_op, address), value in zip(fields, result))
        return result


class DescriptorObservationTests(unittest.TestCase):
    def test_captures_all_five_categories_for_each_mapped_group(self):
        ee = FakeEE()
        observed = manual.descriptor_heads(ee, MANAGER, 123)
        self.assertEqual(observed, {
            "counter": 123,
            "manager": "00100000",
            "groups": [
                {"group": 0, "row": 2,
                 "heads": {"00": 100, "02": 101, "04": 102, "06": 103, "08": 104}},
                {"group": 1, "row": 4,
                 "heads": {"00": 200, "02": 201, "04": 202, "06": 203, "08": 204}},
            ],
        })
        self.assertEqual(ee.header_calls, 2)
        self.assertTrue(all(len(fields) <= 128 for fields in ee.calls))

    def test_scans_at_most_the_group_limit_in_bounded_batches(self):
        ee = FakeEE()
        ee.memory[0x79F894] = manual.DESCRIPTOR_GROUP_LIMIT
        for group in range(manual.DESCRIPTOR_GROUP_LIMIT):
            ee.memory[0x79F898+4*group] = 2 if group % 2 == 0 else 4
        observed = manual.descriptor_heads(ee, MANAGER, 123)
        self.assertEqual(len(observed["groups"]), manual.DESCRIPTOR_GROUP_LIMIT)
        self.assertLessEqual(max(map(len, ee.calls)), manual.READ_BATCH)

    def test_skips_tick_or_manager_change_across_snapshot(self):
        for address, changed in ((0x4F7E0C, 124), (0x4F80AC, MANAGER+4)):
            with self.subTest(address=address):
                ee = FakeEE()
                ee.header_change = {address: changed}
                self.assertIsNone(manual.descriptor_heads(ee, MANAGER, 123))

    def test_skips_invalid_mapping_and_changed_heads(self):
        ee = FakeEE()
        ee.memory[0x79F89C] = CAPACITY
        self.assertIsNone(manual.descriptor_heads(ee, MANAGER, 123))

        ee = FakeEE()
        ee.mutate_after_read = HEADS+20
        self.assertIsNone(manual.descriptor_heads(ee, MANAGER, 123))

    def test_rejects_wrong_initial_tick_or_manager(self):
        ee = FakeEE()
        self.assertIsNone(manual.descriptor_heads(ee, MANAGER, 122))
        self.assertIsNone(manual.descriptor_heads(ee, MANAGER+4, 123))


if __name__ == "__main__":
    unittest.main()
