# Transposed 128×128 e8 and e16 C Stores write back as e32

**Setting the stride to the actual row length triggers an assertion. Increasing it to 512 bytes lets the task release normally, but overwrites the padding in all 128 rows.** The [original case](../../stimuli/cases/shared/c_transpose_store_widths.json) reproduces the failure on Verilator `TestTop` (CUTE `9daeab6`, Legacy ACC).

```bash
CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/c_transpose_store_widths.json
```

## Symptoms

Separate runs of transposed e8 and e16 stores used strides of 128 and 256 bytes, respectively. Both strides are 64-byte aligned, yet both runs triggered `Unaligned or overlapping ACC store rows` at `AccMemoryLS.scala:952`.

With a 512-byte stride, the test prefilled the destination with `0xa5` and stored a zeroed C4. All three element widths issued eight 64-byte PutFull requests per row. Disabling transposition produced the same result.

| Element width | Expected / actual bytes per row | Total excess bytes written | First padding byte overwritten |
| --- | ---: | ---: | --- |
| e8 | 128 / 512 | 49,152 | `0x7a0080`: `a5 → 00` |
| e16 | 256 / 512 | 32,768 | `0x7b0100`: `a5 → 00` |
| e32 control | 512 / 512 | 0 | All bytes matched |

## Cause and recommended fix

In the external CUTE checkout, `TaskController.scala:1065–1074` decodes the instruction's element width, but `AccMemoryLS.scala:229–238,814–818` does not pass it to `driveAccStore`. That function uses a fixed `ResultWidthByte=4` to compute the row length, requires a stride of at least `128 × 4 = 512` bytes, and enables every bit of the write mask (lines 929–969).

Pass the instruction's element width to `driveAccStore` and use it to compute the row length, transpose granularity, request count, and write mask. If the hardware supports only e32, reject narrower widths before issuing any write requests.
