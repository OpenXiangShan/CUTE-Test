# NEMU Golden Regression Analysis

## Scope and method

This report records the local Verilator/NEMU run on 2026-08-06 against the
generated `TestTop` RTL from the external CUTE checkout. CMake was configured
with `CUTE_BUILD_NEMU_GOLDEN_PROVIDER=ON`, which adds the bundled NEMU provider
to all 57 backend-neutral `sequence.*` tests under `cases/`.

The command was:

```sh
ctest --test-dir build/cmake --parallel 32 -R '^sequence\.'
```

The run completed in 825.39 seconds. NEMU starts from the same `memory_init` as
the DUT, executes the decoded operation stream, and supplies byte-exact
expectations for every LSU store row. The six cases under `vcs/cases/` are
external-transport coverage scenarios with no stores. They remain VCS-only and
have no functional memory observation for NEMU to compare.

## Result summary

| Classification | Cases | Store rows compared | Meaning |
| --- | ---: | ---: | --- |
| Passed with a store observation | 6 | 776 | DUT bytes matched NEMU |
| Passed without a store observation | 24 | 0 | Both streams executed, but numerical correctness was not observed |
| DUT/NEMU byte mismatch | 4 | 529 | Both models completed; at least one store row differed |
| NEMU floating-point MMA unsupported | 20 | 0 | Comparison stopped before RTL execution |
| Other unsupported or invalid semantic input | 3 | 0 | Comparison stopped before RTL execution |
| Total | 57 | 1,305 attempted by supported store cases | 30 passed, 27 failed |

The six observed passes are:

- `coverage_ab_load_compute_overlap`
- `coverage_c_store_compute_overlap`
- `coverage_c_transpose_store_widths`
- `coverage_int_mixed_mma`
- `coverage_zero_seeded_int_mma`
- `nemu_golden_smoke`

The observed passing set is not yet broad enough to establish overall compute
correctness. In particular, `coverage_int_mixed_mma` has zero-initialized sparse
memory, and `coverage_zero_seeded_int_mma` is explicitly zero-seeded. The smoke
is a small non-zero 2x2 result and is the strongest passing integer compute
check in this run.

## DUT/NEMU disagreements

Four cases reached the scoreboard and disagreed:

| Case | First observed difference | Pattern |
| --- | --- | --- |
| `coverage_c_nonzero_tail` | `0x4a0060`, byte 2: NEMU `0x80`, DUT `0x00` | Rows 1-16 lose the same byte from a 17x17 e32 C load/store tail |
| `coverage_full_transpose` | `0x620000`, byte 0: NEMU `0x13`, DUT `0xf5` | Full 128x128 transposed A/B load followed by i8 MMA differs across rows |
| `coverage_int_mma` | `0x400000`, byte 0: NEMU `0xe7`, DUT `0x21` | Every result row differs at byte 0 for a non-zero 128x128 i8 MMA with a non-zero i32 accumulator |
| `coverage_matrix_selectors` | `0x560000`, byte 32: NEMU `0x6c`, DUT `0x10` | Both non-default selector computations differ across rows |

These are disagreements, not proven RTL defects. A third independent oracle or
direct inspection of the CUTE data layout is required to assign responsibility.
The repeatable row/offset patterns make the C-tail and selector cases the best
starting points for triage.

## Unsupported cases

The bundled direct NEMU provider does not yet implement FP MMA. This blocks 20
cases covering FP16, BF16, FP8, TF32, rounding modes, special values, and one
transpose-tail FP path:

- `coverage_bf16_overflow`, `coverage_bf16_subnormal`,
  `coverage_bf16_underflow_zero`
- `coverage_fp16_bf16_mma`, `coverage_fp16_finite_destination0`,
  `coverage_fp16_high_address_destination0`,
  `coverage_fp16_k128_destination0`, `coverage_fp16_m9_destination0`,
  `coverage_fp16_negative_infinity_destination0`
- `coverage_fp8_e5m2_infinity`, `coverage_fp8_e5m2_nan`, `coverage_fp8_mma`
- `coverage_loaded_fp_specials`, `coverage_lsu_tail_transpose`,
  `coverage_mma_config_extremes`, `coverage_same_bank_fill_pressure`
- `coverage_tf32_specials`, `coverage_tf32_transpose_exceptions`,
  `coverage_tf32_uniform_exceptions`, `coverage_zero_seeded_fp_mma`

Three additional cases cannot currently produce a golden result:

- `coverage_true_e4_lsu` uses packed e4 LSU, which the provider does not yet
  implement.
- `coverage_element_width_e4` is named e4 but encodes `element_width=3` (e64);
  its 17-column A/B rows exceed the configured 128-byte tile-register row.
- `task_controller_operation_classes` omits the MMA type/shape semantics needed
  by the direct provider and is primarily an operation-class controller smoke.

## Coverage limitations

Twenty-four passing cases have no LSU store. They verify that enabling NEMU for
the full regression does not reject their semantic command streams, but they do
not compare a DUT value. Adding a final non-interfering store is required before
those cases can contribute to functional correctness. The VCS-only transport
cases have the same limitation and additionally inject interface responses that
are not represented by backend-neutral `memory_init`.
