# A 17×17 e4 C Store triggers the full-beat assertion

**All three loads (A, B, and C) complete, but storing the 17-column C matrix triggers an assertion.** The [original case](../../stimuli/cases/shared/true_e4_lsu.json) reproduces the failure on Verilator `TestTop` (CUTE `9daeab6`, Legacy ACC).

```bash
make case CASE=stimuli/cases/shared/true_e4_lsu.json
```

## Symptoms

- `store-c-e4` triggers `ACC store needs nonempty full beats` at `AccMemoryLS.scala:947`. Increasing only the store stride from 64 to 128 bytes triggers the same assertion.
- The task releases normally if the store is removed or if only the store width changes from 17 to 16 columns. The case checks only task completion, so it cannot establish whether e4 packing is correct.

## Cause and recommended fix

In the external CUTE checkout, `src/main/scala/AccMemoryLS.scala:946–947` assumes e32, which fits 16 elements in each 64-byte request. Without a write mask for the final partial beat, the store requires `cols % 16 == 0`. A 17-column row fails this check.

A row of 17 packed e4 elements occupies just 9 bytes, with only 4 valid bits in the last byte. Compute the row length and final beat mask from the element width encoded in the instruction. Check the final nibble and padding in every row.
