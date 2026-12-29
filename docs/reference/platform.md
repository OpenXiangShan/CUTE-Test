# CUTE Test execution and memory model

Read the [JSON test case guide](cases.md) first. This guide assumes familiarity with the sequence fields and hardware interfaces.

## Execution, completion, and timeouts

The JSON runner checks a 32-bit logical `mrelease` mask using the [synchronization register mapping](cases.md#synchronization-registers). The Verilator agent and `SequenceResult.release_mask` expose the physical mask, zero-extended to 32 bits. Timeout and mismatch messages show both masks.

1. **Issue commands.** The runner preloads `memory_init`, resets the DUT once, and issues commands in order. Each AMU command remains valid until the DUT accepts it in a handshake. `command_timeout` limits the wait for each command to `64` cycles by default. Between commands, the runner neither resets the DUT nor waits for the previous task to finish.
2. **Wait for completion.** After the DUT accepts all commands, the runner checks `completion` if present. It waits until the accumulated `mrelease` mask contains every bit set in `release_mask`. The required `release_mask` is a nonzero 32-bit mask. `timeout` is a positive cycle limit. By default, `task_idle` is `true`, so the runner must observe the DUT become busy and then return to idle. This prevents an early release signal from ending the case prematurely.
3. **Drain.** Once the completion conditions hold, the runner continues for `drain_cycles` cycles. With `completion`, the default is `0` cycles. Without it, draining starts as soon as the DUT accepts the last command and lasts `128` cycles by default.
4. **Check results.** After draining, the runner checks `expect_release_mask` and `memory_expect`. `expect_release_mask` only checks that the accumulated mask contains the specified bits. It does not extend the wait. Use `completion` to wait for writeback.

## Memory and response timing

- `memory_init` is an array of initialization entries. Each entry specifies an `address` and either `bytes` or a `pattern` with a `size`. The runner repeats the nonempty `pattern` to fill exactly `size` bytes. An entry can expand to between `1` byte and `16 MiB`. Byte values range from `0..255`.
- Each `memory_expect` entry contains an `address` and a nonempty `bytes` array. Both backends compare final memory contents byte by byte. For each mismatched region, they report the offset, expected value, and actual value of the first difference. Use [NEMU Golden](nemu.md) to also check every row written by a store. Task completion alone does not establish numerical correctness.

### TestTop: TileLink

In a default sequence, `slave_port_0` transfers 32 bytes per beat and channel A stays ready after reset. A Get returns 64 bytes through the matrix ingress. PutFull and PutPartial each return one `AccessAck` on channel D after the last beat. Uninitialized locations in sparse memory read as zero.

`memory_response_latency` and `memory_response_source_delay` both default to `0` and accept values in `0..1000000`. The default response delay is `memory_response_latency + a_source × memory_response_source_delay`. Increasing the first parameter lets more requests remain outstanding. Increasing the second can reorder responses across sources while preserving order within each source. See [int_mma.json](../../stimuli/cases/shared/int_mma.json). For per-request delays, matrix data, or reset injection, see [VCS-specific stimuli](vcs.md#vcs-specific-stimuli).

When integrating a new top-level module, preserve the full 64-bit LocalMMU `RequestSourceID` in `A.user.AmeIndex`, `D.user.AmeIndex`, and the matrix ingress `sourceId`. A matrix response copies `A.user.AmeIndex` from the request. Using the narrower external `a_source` would lose the allocation tag the loader needs to complete the request. The current eight-group `TestTop` recovers the channel from the source ID prefixes that TLXbar assigns in reverse order: `channel = 7 - (a_source >> 2)`. If you change the grouping or prefix allocation, review this mapping in both backends.

### TestTopWithL2: CHI

Matrix data travels inside the top-level module. The CHI memory model uses `memory_response_latency` and ignores the TileLink-specific `memory_response_source_delay`. If the latency is `0` or omitted, VCS uses 8 cycles and Verilator sequences use 0 cycles. Set the same positive value explicitly when comparing backends.

The write-back L2 cache may still hold dirty data when a case ends. Before checking expected values, both scoreboards overlay the bytes observed at the `io.l2Write` probe on the corresponding bytes in backing memory, respecting the write mask.
