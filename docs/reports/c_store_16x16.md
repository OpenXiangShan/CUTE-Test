# A 16×16 e32 C Store reads the wrong accumulator addresses starting at row 9

**A non-transposed C Store writes all 16 rows, but the last 8 rows contain stale values from the 16 adjacent columns to the right of the first 8 rows.** On the local `TestTop` (`A1BLCL1CS2`) at CUTE `9dde3ae`, both cases reproduced the failure in five consecutive Verilator runs each. VCS reported the same addresses and values.

```bash
CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/c_store_16x16.json
make case CASE=stimuli/repro/c_store_16x16.json
```

## Symptoms

Both cases load and store C0 with a 64-byte stride and prefill the destination with `0xa5`. The task releases normally and returns to idle. All 16 TileLink PutFull addresses are correct. An additional byte-by-byte comparison in Verilator confirmed that all of the first 512 bytes match and all of the last 512 bytes differ. The first mismatch is at `C[8,0]` (`0x4b0000 + 8×64 = 0x4b0200`).

| Case | Expected bytes in the last 8 rows | Actual bytes in the last 8 rows |
| --- | --- | --- |
| [Regression: zero C0, then load a different value into each row](../../stimuli/cases/shared/c_store_16x16.json) | `0x09`–`0x10` | All `0x00` |
| [Diagnostic: first mark columns 16–31 of the first 8 rows with an 8×32 load](../../stimuli/repro/c_store_16x16.json) | All `0x22` | Each row contains its corresponding marker, `0x80`–`0x87` |

Keeping the 16×16 load and widening only the store to 16×128 (512-byte stride) produces correct values in the first 16 columns of every row. This confirms that the last 8 rows loaded correctly. An 8×16 load followed by an 8×16 store also passes.

## Cause and recommended fix

In the external CUTE checkout, `src/main/scala/MultiChannelAccMLS.scala` uses two different addresses within each bank for the same row group:

- **Load (lines 518–519 and 675):** Each group contains 8 rows, and successive groups start 16 entries apart. Each 64-byte row occupies two 32-byte entries, so each bank writes `0,1` and then `16,17`.
- **Store (lines 880–886 and 998):** The non-transposed path uses `TotalScpReadCount` directly as the read address and reads `0,1,2,3` in order. Entries `2,3` hold columns 16–31 of the first 8 rows, exactly where the markers were placed.

Reuse the load address mapping for stores: `row_group × (Tensor_MN / Matrix_MN) + entry_offset_within_group`. After reading the valid entries of the current row, advance to the base address of the next row group. Keep the read count based on the actual row width. Verify the fix with both cases above and the 8×16 and 16×128 controls.
