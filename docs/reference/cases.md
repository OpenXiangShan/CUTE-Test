# CUTE RTL test cases

## Suite directories

- `stimuli/cases/shared/`: General RTL sequences that run on both backends. This suite is registered by default.
- `stimuli/cases/vcs/`: Interface control, self-checking events, and reset injection. Requires `BACKEND=vcs` and `TOP=TestTop`.
- `stimuli/cases/mxfp4/`: Requires `TestTop` RTL with MXFP4 support.
- `stimuli/cases/mxfp8/`: Requires RTL with `enableMxfp8Fp32` enabled.

Set `CUTE_PATH` as described in the [quick start](../../README.md#quick-start). Use `SUITE` to select which suites to register, separating multiple names with spaces. When configuring CMake directly, use `-DCUTE_SUITE="shared;mxfp4"`. `BUILD_TESTING` controls the framework self-tests separately.

```bash
make test SUITE="shared mxfp4"
make BACKEND=vcs test SUITE="shared vcs"
make BACKEND=vcs coverage SUITE="shared vcs mxfp4 mxfp8" JOBS=8
make case CASE=stimuli/cases/shared/int_mma.json
```

`stimuli/repro/` contains archived bug reproducers outside the CTest suites. `tools/randgen/randgen.py promote` saves random test reproducers under `stimuli/repro/randgen/`. Run an archived JSON file individually with `make case CASE=...`. See [random test generation](randgen.md) for details on generating and archiving cases. `make case` selects the simulator using `BACKEND` and `TOP`. The file's directory has no effect on backend selection.

## JSON v1 example

This sequence loads A with ones and B with twos, clears the accumulator, performs a `u8 × u8 → i32` matrix multiply-accumulate, writes the result back, and waits for release. Each dot product yields `64 × 1 × 2 = 128`. `memory_expect` checks only the four little-endian bytes of the first i32. Save the sequence as `example.json` and run `make case CASE=example.json`.

```json
{
  "version": 1,
  "name": "u8-mma-writeback",
  "command_timeout": 2048,
  "completion": {"release_mask": "0x8", "timeout": 10000},
  "memory_init": [
    {"address": "0x800000", "pattern": [1], "size": 512},
    {"address": "0x801000", "pattern": [2], "size": 8192}
  ],
  "operations": [
    {"type": "lsu", "target": "a", "matrix": 0, "address": "0x800000",
     "stride": 64, "rows": 8, "columns": 64},
    {"type": "lsu", "target": "b", "matrix": 1, "address": "0x801000",
     "stride": 64, "rows": 64, "columns": 128},
    {"type": "mzero", "matrix": 4},
    {"type": "mma", "label": "u8-u8-i32", "source_a": 0, "source_b": 1,
     "destination": 0, "destination_type": 2, "m": 8, "n": 128, "k": 64},
    {"type": "lsu", "store": true, "target": "acc", "matrix": 0,
     "address": "0x804000", "stride": 512, "rows": 8, "columns": 128, "element_width": 2},
    {"type": "release", "sync_read": 3}
  ],
  "memory_expect": [{"address": "0x804000", "bytes": [128, 0, 0, 0]}]
}
```

## Fields and operations

The root object requires `version` (always `1`), a nonempty `name` string, and a nonempty `operations` array. All other root fields are optional. Use nonnegative JSON integers for numbers. You can also express values such as addresses and masks as strings prefixed with `0x`. Use `true` or `false` for booleans. The [parser](../../src/core/sequence_format.cpp) rejects unknown fields, missing required fields, invalid enum values, and numbers outside the encoding range.

Every operation requires a `type`. Add an optional `label` to identify a failing step. The table lists encoding ranges and defaults. The selected RTL must also support the instructions and shapes you use.

| `type` | Other required fields | Description |
| --- | --- | --- |
| `lsu` | `target` (`a`, `b`, or `acc`), `matrix`, `address` | Loads by default. Set `store: true` to store or `transpose: true` to transpose. `rows`, `columns`, and `stride` default to `128`, `64`, and `32`, respectively. The address and row stride are 48-bit values in bytes. `element_width` defaults to `0`. Codes `0..3` select e8/e16/e32/e64, `4` selects scales, and `7` selects packed e4. Codes `5` and `6` are reserved. |
| `mzero` | `matrix` | The low two bits select the physical register. Bit 2 selects the operand or accumulator register file. In the example, `4` clears accumulator `0`. |
| `mma` | `source_a`, `source_b`, `destination` | `m`, `n`, and `k` default to `128`, `128`, and `64`, respectively. `source_a_type`, `source_b_type`, `destination_type`, and `rounding_mode` default to `0`. `is_fp`, `saturate`, and `block_scaled` default to `false`. |
| `release` | `sync_read` (`0..31`) | Selects the release bit. For example, `3` corresponds to mask `0x8`. |
| `raw_amu_ctrl` | `op` (`0..3`), `words` (exactly 4 unsigned 32-bit integers) | Supplies the 126-bit AMU data payload, least significant word first. `words[3]` must be at most `0x3fffffff`. [Golden](nemu.md) has limited support for raw operations. |

Matrix indices range from `0..15`, dimensions from `0..511`, and element width, type, and rounding codes from `0..7`. The encoder sends the dimensions and strides you specify.

### Block-scaled MMA

Use `element_width: 4` for scale transfers to or from `a` and `b`. Both targets share the scale registers indexed by `matrix`. For both A and B scales, `rows` counts logical rows in the scale matrix and `columns` counts scales per row. Each scale takes one byte. Use `store: true` for scale writeback.

Set `block_scaled: true` to set AMU data bit 53. Set both source types to the same code from the table, `is_fp: true` and `destination_type: 2` for FP32 output.

| Format | `source_a_type` and `source_b_type` | Data `element_width` | Scale | Elements per scale |
| --- | ---: | ---: | --- | ---: |
| NVFP4 | 0 | 7 | E4M3 | 16 |
| MXFP4 | 1 | 7 | E8M0 | 32 |
| MXINT4 | 2 | 7 | E8M0 | 32 |
| MXFP8 E5M2 | 3 | 0 | E8M0 | 32 |
| MXFP8 E4M3 | 4 | 0 | E8M0 | 32 |

See [partial_k33.json](../../stimuli/cases/mxfp4/partial_k33.json) for an MXFP4 MMA with K=33 and [precision_cancellation.json](../../stimuli/cases/mxfp8/precision_cancellation.json) for both MXFP8 formats.

### How stride, rows, and columns determine the layout

- For A data, `rows` is M and `columns` is K. The default memory layout has M rows of K elements each.
- For B data, `rows` is K and `columns` is N. The default memory layout has N rows of K elements each.
- In both layouts, `stride` is the distance in bytes between the starts of consecutive rows. M, N, and K count elements. `element_width` determines how much space those elements occupy. With `transpose` enabled, the layout has K columns of M elements for A or N elements for B, filled one column at a time.

## MXFP4 writeback reference calculation

In [`tools/mxfp4_expected_memory/`](../../tools/mxfp4_expected_memory/), `reference.py` computes E2M1/E8M0 dot products with FP32 round-to-nearest-even after each live 32-element block. `test_reference.py` uses each MMA's `m`, `n`, and `k` and checks every expected writeback byte in `stimuli/cases/mxfp4/`. Run it with `python3 -m unittest tools.mxfp4_expected_memory.test_reference`.
