# A 17×17 e32 C matrix writeback is incomplete despite normal task release

**The multichannel C Store writes only to the first 8 rows and overwrites the row padding.** The [original case](../../stimuli/repro/c_nonzero_tail.json) reproduces the failure on Verilator `TestTop` (CUTE `9dde3ae` with local changes to `TestTop`).

```bash
CUTE_DEBUG_SEQ=1 make case CASE=stimuli/repro/c_nonzero_tail.json
```

## Symptoms

- The runner received `release_mask=0x80000` at cycle 102, and the task went idle at cycle 104. The first element was correct. The last element, `C[16,16]` at `0x4a0000 + 16×128 + 16×4 = 0x4a0840`, still held the prefill bytes `a5 a5 a5 a5` instead of the expected `00 00 80 3f`. Draining for another 512 cycles gave the same result.
- TileLink accepted 34 Get requests, including one for `0x1a0840`. The writeback path issued only 23 PutFull requests (two beats each), covering just 16 distinct block addresses from `0x4a0000` through `0x4a03c0`. Prefilling the first row's padding with `0xa5` confirmed that the store zeroed all 60 bytes starting at `0x4a0044`.

## Causes and recommended fixes

The line numbers below refer to `src/main/scala/MultiChannelAccMLS.scala` in the external CUTE revision listed above.

1. **The condition for advancing to the next row group is unreachable (lines 933–961).** Each write transfers 64 bytes. The column counter advances through `0, 16, 32, …`, but must equal `17−16=1` to advance to the next group of 8 rows. At a byte offset of 128, the write address coincides with the start of the next row. Advance based on the number of blocks per row. For the last block, enable only the low 4 bytes in `RequestMask` to protect the padding.
2. **The completion threshold is too low (lines 969–1058).** `Max_Store_Memory_Time` rounds down the total byte count to whole blocks, so `StoreAckDone` requires only `⌊17×68/64⌋=18` acknowledgments. Each bank sets `end` after issuing `⌊18/8⌋=2` requests and can still issue more. Assign read and write counts to each bank based on valid rows. Enable only bank 0 for the final group and wait for acknowledgments for all `17×⌈68/64⌉=34` writes before signaling completion.
3. **Load and store use different register addresses (lines 518–520, 880–882, and 998).** The load advances 16 entries per bank for each group of 8 rows, placing the last element in bank 0 at entry `2×16+2=34`. The store reads sequentially from entry 0, reading at most 6 entries per bank, so it never reaches that value. Reuse the load mapping for row groups and block addresses.

## Recommended regression tests

In control runs, `8×16` passed, `8×17` missed the last element of every row, and `16×16` wrote to all the correct addresses but produced incorrect data starting at row 9. After the fix, rerun all three sizes and the original case with distinct data in each row. Check both the valid data and the padding in every row.
