"""Determinism, legality-mirror and template-invariant tests.

Run: python3 tools/randgen/randgen.py selftest
  or: python3 -m unittest discover -s tests/randgen
"""

import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "randgen"))

import constraints
from rng import Rng, derive_seed
from templates import TEMPLATES


def render(template, params, index, master=20260915):
    return TEMPLATES[template](Rng(derive_seed(master, template, index)),
                               params)


class TestRng(unittest.TestCase):
    def test_stream_is_version_stable_reference(self):
        # Golden values recorded from this implementation on 2026-09-15;
        # seed 0 -> canonical SplitMix64 0xe220a8397b1dcdaf confirms the
        # algorithm; any change to this stream breaks every archive.
        self.assertEqual(hex(Rng(0).next_u64()), "0xe220a8397b1dcdaf")
        rng = Rng(0x0123456789ABCDEF)
        self.assertEqual([rng.below(1000) for _ in range(8)],
                         [965, 243, 966, 740, 752, 746, 501, 9])

    def test_same_seed_same_stream(self):
        first = Rng(42)
        second = Rng(42)
        self.assertEqual([first.next_u64() for _ in range(100)],
                         [second.next_u64() for _ in range(100)])

    def test_below_uniformity_smoke(self):
        rng = Rng(7)
        counts = [0] * 5
        for _ in range(5000):
            counts[rng.below(5)] += 1
        for count in counts:
            self.assertGreater(count, 800)

    def test_derive_seed_distinct(self):
        seeds = {derive_seed(1, "load_pressure", i) for i in range(100)}
        self.assertEqual(len(seeds), 100)


class TestValidate(unittest.TestCase):
    def legal_case(self):
        builder = render("load_pressure", {}, 0).text
        return json.loads(builder)

    def test_generated_cases_are_legal(self):
        for index in range(20):
            for name in ("load_pressure", "mma_chain"):
                case = json.loads(render(name, {}, index).text)
                self.assertEqual([], constraints.validate(case),
                                 "{} #{}".format(name, index))

    def test_msync_widths(self):
        for width in (8, 16, 32):
            for name in ("load_pressure", "mma_chain"):
                for index in range(10):
                    case = json.loads(render(name, {"msync_regs": width}, index).text)
                    self.assertEqual([], constraints.validate(case, msync_regs=width))
                case["operations"][-1]["sync_read"] = width
                case["completion"]["release_mask"] = hex(1 << width)
                case["expect_release_mask"] = 1 << width
                errors = constraints.validate(case, msync_regs=width)
                for field in ("sync_read", "completion:", "expect_release_mask"):
                    self.assertTrue(any(field in error for error in errors))

    def test_stress_cases_are_legal(self):
        for index in range(10):
            case = json.loads(render(
                "load_pressure", {"hintq_stress": True}, index).text)
            self.assertEqual([], constraints.validate(case))
            case = json.loads(render(
                "mma_chain", {"shape_stress": True, "store_policy": "all"},
                index).text)
            # shape_stress mixes in BUG_DIM_POOL (9/17/33) m values, so the
            # mma design invariants must be off for these tagged cases.
            self.assertEqual([], constraints.validate(case,
                                                      design_strict=False))

    def test_design_strict_catches_shape_and_combo_drift(self):
        case = json.loads(render("mma_chain", {}, 0).text)
        mma = next(op for op in case["operations"]
                   if op["type"] == "mma")
        mma["n"] = 127
        self.assertTrue(any("Tensor_MN" in e
                            for e in constraints.validate(case)))
        mma["n"] = 128
        mma["k"] = 24
        self.assertTrue(any("ReduceWidthByte" in e
                            for e in constraints.validate(case)))
        mma["k"] = 32
        # The floor is in bytes: e16 sources with k=16 reach 32B and are
        # corpus-legal (bf16_underflow_zero), so must pass.
        mma["source_a_type"] = mma["source_b_type"] = 1
        mma["is_fp"] = True
        mma["k"] = 16
        mma["m"] = 12
        self.assertTrue(any("Matrix_MN" in e
                            for e in constraints.validate(case)))
        mma["m"] = 16
        mma["source_a_type"] = 3
        self.assertTrue(any("vetted" in e
                            for e in constraints.validate(case)))
        mma["source_a_type"] = mma["source_b_type"] = 4
        mma["is_fp"] = False
        mma["k"] = 32
        self.assertEqual([], constraints.validate(case))

    def test_catches_unknown_key(self):
        case = self.legal_case()
        case["surprise"] = 1
        self.assertTrue(constraints.validate(case))

    def test_catches_bad_width(self):
        case = self.legal_case()
        case["operations"][0]["element_width"] = 9
        self.assertTrue(constraints.validate(case))

    def test_nemu_strict_rejects_width7_and_raw_amu(self):
        case = self.legal_case()
        case["operations"][0]["element_width"] = 7
        self.assertTrue(constraints.validate(case, nemu_strict=True))
        self.assertEqual([], constraints.validate(case, nemu_strict=False))

        case = self.legal_case()
        case["operations"].append({"type": "raw_amu_ctrl", "value": 1})
        self.assertTrue(constraints.validate(case, nemu_strict=True))

    def test_catches_mask_fence_mismatch(self):
        case = self.legal_case()
        case["completion"]["release_mask"] = "0x2"
        self.assertTrue(constraints.validate(case))

    def test_catches_pattern_and_bytes(self):
        case = self.legal_case()
        entry = case["memory_init"][0]
        entry["bytes"] = entry["pattern"]
        self.assertTrue(constraints.validate(case))

    def test_l2_forbidden_keys(self):
        case = self.legal_case()
        case["transport"] = {}
        self.assertTrue(constraints.validate(case))


class TestLoadPressure(unittest.TestCase):
    def test_default_streams_stay_in_safe_band(self):
        for index in range(50):
            meta = render("load_pressure", {}, index).meta
            self.assertIn(meta["streams"], (1, 2))

    def test_stress_streams_enter_dead_zone(self):
        seen = set()
        for index in range(30):
            meta = render("load_pressure", {"hintq_stress": True}, index).meta
            self.assertIn(meta["streams"], (3, 4))
            seen.add(meta["streams"])
        self.assertGreaterEqual(seen, {3, 4})

    def test_slots_unique_and_rotating(self):
        for index in range(20):
            generated = render("load_pressure", {}, index)
            case = json.loads(generated.text)
            streams = generated.meta["streams"]
            loads = [op for op in case["operations"]
                     if op["type"] == "lsu"]
            self.assertEqual(len(loads) % streams, 0)
            for start in range(0, len(loads), streams):
                slots = [op["matrix"] for op in
                         loads[start:start + streams]]
                self.assertEqual(len(slots), len(set(slots)),
                                 "slot collision in round at op {}".format(
                                     start))

    def test_regions_disjoint(self):
        for index in range(20):
            case = json.loads(render("load_pressure", {}, index).text)
            spans = []
            for entry in case["memory_init"]:
                address = int(entry["address"], 16)
                spans.append((address, address + entry["size"]))
            spans.sort()
            for (_, end), (next_start, _) in zip(spans, spans[1:]):
                self.assertLessEqual(end, next_start)

    def test_determinism(self):
        for index in range(10):
            self.assertEqual(render("load_pressure", {}, index).text,
                             render("load_pressure", {}, index).text)


class TestMmaChain(unittest.TestCase):
    def test_slots_globally_disjoint(self):
        for index in range(30):
            case = json.loads(render("mma_chain", {}, index).text)
            used = set()
            for op in case["operations"]:
                if op["type"] == "mma":
                    for field in ("source_a", "source_b", "destination"):
                        self.assertNotIn(op[field], used,
                                         "slot reuse across chains")
                        used.add(op[field])

    def test_vetted_combos_only(self):
        allowed = {tuple(sorted(combo.items()))
                   for combo in list(constraints.VETTED_MMA_INT.values())
                   + list(constraints.VETTED_MMA_FP.values())}
        for index in range(30):
            case = json.loads(render("mma_chain", {}, index).text)
            for op in case["operations"]:
                if op["type"] != "mma":
                    continue
                fields = {key: op[key] for key in
                          ("source_a_type", "source_b_type",
                           "destination_type", "is_fp")}
                self.assertIn(tuple(sorted(fields.items())), allowed)

    def test_default_store_budget(self):
        for index in range(40):
            meta = render("mma_chain", {}, index).meta
            self.assertLessEqual(meta["store_count"], 1)

    def test_store_policy_all(self):
        for index in range(10):
            meta = render("mma_chain", {"store_policy": "all"}, index).meta
            self.assertEqual(meta["store_count"], meta["chains"])

    def test_shape_stress_tagged(self):
        for index in range(10):
            meta = render("mma_chain", {"shape_stress": True}, index).meta
            self.assertTrue(meta["known_bug_shapes"])
            self.assertIn("shape_stress", meta["tags"])

    def test_stride_matches_row_bytes(self):
        for index in range(20):
            case = json.loads(render("mma_chain", {}, index).text)
            for op in case["operations"]:
                if op["type"] == "lsu":
                    expected = op["columns"] * constraints.ELEMENT_BYTES[
                        op["element_width"]]
                    self.assertEqual(int(op["stride"], 16), expected)

    def test_determinism(self):
        self.assertEqual(render("mma_chain", {}, 3).text,
                         render("mma_chain", {}, 3).text)


class TestManifestRoundtrip(unittest.TestCase):
    def test_render_is_pure(self):
        first = render("load_pressure", {"hintq_stress": True}, 5).text
        second = render("load_pressure", {"hintq_stress": True}, 5).text
        self.assertEqual(first, second)


if __name__ == "__main__":
    unittest.main(verbosity=2)
