"""Run with python3 -m unittest tools.mxfp4_expected_memory.test_reference."""

import json
from pathlib import Path
import unittest

from tools.mxfp4_expected_memory.reference import mma


class TestMxfp4Reference(unittest.TestCase):
    def test_directed_case_writebacks(self):
        case_dir = Path(__file__).resolve().parents[2] / "stimuli" / "cases" / "mxfp4"
        case_paths = sorted(case_dir.glob("*.json"))
        self.assertTrue(case_paths)
        for path in case_paths:
            with self.subTest(case=path.stem):
                case = json.loads(path.read_text(encoding="utf-8"))
                self.check_case_writeback(case)

    def check_case_writeback(self, case):
        """Recompute the non-transposed MXFP4 fixtures in order."""
        memory = {}
        for region in case["memory_init"]:
            base = int(region["address"], 0)
            pattern = bytes(region["pattern"])
            for offset in range(region["size"]):
                memory[base + offset] = pattern[offset % len(pattern)]

        operands = {}
        accumulators = {}
        written = set()
        for operation in case["operations"]:
            kind = operation["type"]
            if kind == "lsu":
                base = int(operation["address"], 0)
                stride = operation["stride"]
                rows, columns = operation["rows"], operation["columns"]
                target, matrix = operation["target"], operation["matrix"]
                self.assertFalse(operation.get("transpose", False))
                if operation.get("store", False):
                    self.assertEqual((target, operation["element_width"]), ("acc", 2))
                    values = accumulators[matrix]
                    self.assertEqual(len(values), rows)
                    for row, words in enumerate(values):
                        self.assertEqual(len(words), columns)
                        row_data = b"".join(word.to_bytes(4, "little") for word in words)
                        for offset, value in enumerate(row_data):
                            address = base + row * stride + offset
                            memory[address] = value
                            written.add(address)
                elif target == "acc":
                    self.assertEqual(operation["element_width"], 2)
                    accumulators[matrix] = [
                        [int.from_bytes(bytes(memory[base + row * stride + column * 4 + byte]
                                              for byte in range(4)), "little")
                         for column in range(columns)]
                        for row in range(rows)]
                else:
                    self.assertIn(target, ("a", "b"))
                    scale = operation.get("scale_load", False)
                    self.assertEqual(operation.get("element_width", 0), 0 if scale else 7)
                    if scale:
                        self.assertEqual(operation["scale_compute_type"], 10)
                    elif target == "b":
                        rows, columns = columns, rows
                    row_bytes = columns if scale else (columns + 1) // 2
                    operands[target, matrix, scale] = [
                        bytes(memory[base + row * stride + offset] for offset in range(row_bytes))
                        for row in range(rows)]
            elif kind == "mzero":
                self.assertIn(operation["matrix"], range(4, 8))
                accumulators[operation["matrix"] - 4] = None
            elif kind == "mma":
                a, b = operation["source_a"], operation["source_b"]
                destination = operation["destination"]
                m, n = operation["m"], operation["n"]
                self.assertTrue(operation["is_fp"])
                self.assertEqual((operation["source_a_type"], operation["source_b_type"],
                                  operation["destination_type"]), (7, 7, 2))
                self.assertEqual(operation["scale_compute_type"], 10)
                self.assertEqual(operation.get("rounding_mode", 0), 0)
                self.assertEqual(len(operands["a", a, False]), m)
                self.assertEqual(len(operands["b", b, False]), n)
                accumulator = accumulators[destination]
                # A load can seed a larger C tile than the MMA updates.
                initial_c = (None if accumulator is None
                             else [row[:n] for row in accumulator[:m]])
                result = mma(
                    operands["a", a, False], operands["b", b, False],
                    operands["a", a, True], operands["b", b, True],
                    k=operation["k"], initial_c=initial_c)
                if accumulator is None:
                    accumulators[destination] = result
                else:
                    for row, updated in zip(accumulator, result):
                        row[:n] = updated
            else:
                self.assertEqual(kind, "release")

        checked = set()
        for entry in case["memory_expect"]:
            base = int(entry["address"], 0)
            addresses = range(base, base + len(entry["bytes"]))
            self.assertEqual(bytes(memory[address] for address in addresses),
                             bytes(entry["bytes"]), entry["address"])
            checked.update(addresses)
        self.assertTrue(written)
        self.assertFalse(written - checked, "memory_expect must check every written byte")

    def test_low_high_nibbles_and_sign(self):
        # 0.5 * 1.5 + (-1) * 2 = -1.25; swapping one side changes the result.
        self.assertEqual(mma([b"\xa1"], [b"\x43"], [b"\x7f"], [b"\x7f"], k=2),
                         [[0xBFA00000]])

    def test_distinct_scales_for_both_blocks_and_operands(self):
        a = b"\x22" * 16 + b"\x55" * 16  # 32 ones, then 32 threes.
        b = b"\x22" * 32
        result = mma([a, a], [b, b], [b"\x7f\x81", b"\x81\x7f"],
                     [b"\x7f\x80", b"\x80\x7f"], k=64)
        # The four sums are 800, 448, 320, and 352 (CUTE's PE fixtures).
        self.assertEqual(result, [[0x44480000, 0x43E00000], [0x43A00000, 0x43B00000]])

    def test_only_live_k_and_scales_participate(self):
        a = [b"\x22" * 16 + b"\x72" + b"\x77" * 15]
        b = [b"\x22" * 32]
        scales = [b"\x7f\xff"]
        self.assertEqual(mma(a, b, scales, scales, k=32), [[0x42000000]])
        self.assertEqual(mma(a, b, [b"\x7f\x80"], [b"\x7f\x7f"], k=33),
                         [[0x42080000]])  # 32 + 2; high nibble at K=33 is padding.
        self.assertEqual(mma(a, b, scales, scales, k=33), [[0x7FC00000]])

    def test_round_after_each_block(self):
        one_term = b"\x02" + b"\x00" * 15
        self.assertEqual(mma([one_term * 2], [b"\x22" * 32], [b"\x67\x67"],
                             [b"\x7f\x7f"], k=64, initial_c=[[0x3F800000]]),
                         [[0x3F800000]])  # 1.0 stays even at both half-ULP ties.
        self.assertEqual(mma([b"\x02"], [b"\x02"], [b"\x67"], [b"\x7f"],
                             k=1, initial_c=[[0x3F800001]]), [[0x3F800002]])

    def test_signed_zero_uses_only_live_products(self):
        a = [b"\x88" * 16 + b"\x08"]
        b = [b"\x22" * 17]
        scales = [b"\x7f\x7f"]
        self.assertEqual(mma(a, b, scales, scales, k=33, initial_c=[[0x80000000]]),
                         [[0x80000000]])
        self.assertEqual(mma(a, b, scales, scales, k=34, initial_c=[[0x80000000]]),
                         [[0x00000000]])

    def test_extreme_scales(self):
        self.assertEqual(mma([b"\x02"], [b"\x02"], [b"\x00"], [b"\x69"], k=1),
                         [[0x00000001]])  # Exact minimum FP32 subnormal.
        self.assertEqual(mma([b"\x0a"], [b"\x02"], [b"\x00"], [b"\x68"], k=1),
                         [[0x80000000]])  # Negative half of the minimum, ties to -0.
        a = [b"\x02" + b"\x00" * 15 + b"\x0a"]
        b = [b"\x22" * 17]
        self.assertEqual(mma(a, b, [b"\xfe\xfe"], [b"\x80\x80"], k=33),
                         [[0x7F800000]])  # First block overflows; next finite block keeps +Inf.
        self.assertEqual(mma(a, b, [b"\xfe\xff"], [b"\x80\x80"], k=33),
                         [[0x7FC00000]])  # An active NaN scale still changes the result.

    def test_rejects_k_outside_hardware_limit(self):
        for k in (0, 65, 128):
            with self.subTest(k=k), self.assertRaisesRegex(ValueError, r"K.*\[1, 64\]"):
                mma([b"\x22" * 64], [b"\x22" * 64], [b"\x7f" * 4], [b"\x7f" * 4], k=k)
