import copy
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("check_physics_trace", ROOT / "tools/check_physics_trace.py")
trace = importlib.util.module_from_spec(spec)
spec.loader.exec_module(trace)


def sample():
    body_words = [0] * trace.BODY_WORDS
    body_words[0x1A8 // 4] = 17
    body_words[0x1AC // 4] = trace.BODY_TABLE
    entry = {
        "pc": trace.HOLDER_PC,
        "ra": 0x00401008,
        "caller_pc": 0x00401000,
        "tick": 40,
        "holder": 0x00D01000,
        "holder_table": 0x00507508,
        "record": 0x00D02000,
        "object": 0x00D03000,
        "owner": 0x00D04000,
        "body": 0x00D05000,
        "activation_source": 0x00D03048,
        "activation": 1,
        "ready": 0,
        "body_counter": 17,
        "dt_bits": 0x3C888889,
        "body_words": body_words,
    }
    returned = {
        "pc": entry["ra"], "tick": 40,
        "holder": entry["holder"], "holder_table": entry["holder_table"],
        "record": entry["record"], "object": entry["object"],
        "owner": entry["owner"], "body": entry["body"],
        "activation": 1, "ready": 0, "v0": 0, "v1": 0,
        "body_words": body_words.copy(),
    }
    return {
        "schema": "rdr-physics-trace-v1",
        "environment": {
            "serial": "SLUS-20500", "crc": "E169BAF8", "profile": "private",
            "muted": True, "memory_cards": False, "save_state_loaded": False,
            "game_data_transferred": False,
        },
        "frames": [{
            "frame": 1, "tick": 40, "boundary_pc": 0x001005C8,
            "dt_bits": 0x3C888889, "cp0_count": 1000,
            "vblank_count": 20, "submission_count": 10,
            "calls": [{"ordinal": 0, "entry": entry, "return": returned, "services": [
                dict(target=target, body=entry["body"], entry_ra=link,
                     dt_bits=entry["dt_bits"], return_v0=0)
                for target, link in ((trace.BODY_STEP, 0x2B723C), (trace.BODY_INTEGRATE, 0x3EDDD4))
            ]}],
        }],
    }


class PhysicsTraceTests(unittest.TestCase):
    def test_accepts_paired_frame_correlated_holder_call(self):
        result = trace.validate(sample())
        self.assertEqual((result["frames"], result["holder_calls"],
                          result["distinct_holders"], result["distinct_bodies"]), (1, 1, 1, 1))

    def test_rejects_unlinked_callsite(self):
        data = sample()
        data["frames"][0]["calls"][0]["entry"]["caller_pc"] += 4
        with self.assertRaisesRegex(ValueError, "linked 002B7030"):
            trace.validate(data)

    def test_rejects_body_counter_snapshot_mismatch(self):
        data = sample()
        data["frames"][0]["calls"][0]["entry"]["body_counter"] += 1
        with self.assertRaisesRegex(ValueError, r"disagrees with \+0x1A8"):
            trace.validate(data)

    def test_rejects_missing_return_snapshot(self):
        data = sample()
        data["frames"][0]["calls"][0]["return"]["body_words"] = []
        with self.assertRaisesRegex(ValueError, "expected 108 body words"):
            trace.validate(data)

    def test_rejects_nonisolated_profile(self):
        data = sample()
        data["environment"]["memory_cards"] = True
        with self.assertRaisesRegex(ValueError, "memory_cards"):
            trace.validate(data)

    def test_require_linked_body_services_and_observed_time(self):
        for change in ("missing", "reversed", "link", "dt", "wrong dt", "ready"):
            data = sample()
            call = data["frames"][0]["calls"][0]
            services = call["services"]
            if change == "missing":
                services.clear()
            elif change == "reversed":
                services.reverse()
            elif change == "link":
                services[0]["entry_ra"] = 0x456E28
            elif change == "dt":
                del services[1]["dt_bits"]
            elif change == "wrong dt":
                services[0]["dt_bits"] += 1
            else:
                call["return"]["ready"] = 1
            with self.subTest(change=change), self.assertRaises(ValueError):
                trace.validate(data)

    def test_rejects_gaps_even_with_contiguous_frame_ids(self):
        data = sample()
        frame = data["frames"][0]
        for tick in (40, 42):
            data["frames"] = [frame, dict(frame, frame=2, tick=tick, calls=[])]
            with self.assertRaisesRegex(ValueError, "skipped"):
                trace.validate(data)

    def test_rejects_counter_regression(self):
        data = sample()
        next_frame = copy.deepcopy(data["frames"][0])
        next_frame["frame"] = 2
        next_frame["tick"] = 39
        next_frame["calls"] = []
        data["frames"].append(next_frame)
        with self.assertRaisesRegex(ValueError, "regressed"):
            trace.validate(data)


if __name__ == "__main__":
    unittest.main()
