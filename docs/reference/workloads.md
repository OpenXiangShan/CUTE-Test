# NEMU Control workloads

Control mode loads a NEMU shared library built with `CONFIG_SHARE_CTRL`, runs an RV64 bare-metal program, and translates AMU callbacks into `AmuCtrl` commands for the DUT. Both backends require `TOP=TestTop`.

## Run the bundled smoke test

Set `CUTE_PATH` as described in the [quick start](../../README.md#quick-start) and run `make init` before first use. Install RISC-V GNU binutils (`as`, `ld`, and `objcopy`). The default tool prefix is `riscv64-unknown-elf-`.

```bash
make nemu-ctrl
make ctrl-workloads

# Use VCS with a different tool prefix
make BACKEND=vcs ctrl-workloads RISCV_PREFIX=riscv64-linux-gnu-
```

`ctrl-workloads` invokes the [workload Makefile](../../stimuli/workloads/Makefile) to generate `build/workloads/nemu_ctrl_smoke.bin`. It keeps the `.elf` file in the same directory for disassembly. Use `NEMU_CTRL_LIB=/path/to/ctrl.so` to specify an existing [Control library](nemu.md#build).

## Synchronization and pass criteria

- **Loads:** Before dispatching each load, the runner copies the input from NEMU PMEM to DUT memory one row at a time, accounting for the address, stride, element width, and transpose setting. This captures changes the guest makes at runtime.
- **Stores:** The DUT writes the destination data. The runner waits for the DUT to finish the store before allowing the NEMU callback to return and PMEM to update. At the next AMU command or the end of the current NEMU run, it compares the bytes on both sides row by row. The first mismatch report includes the address, row number, byte offset, and both values. VCS also rejects unknown bits in enabled bytes of TileLink Put writes.
- **Releases:** The runner rejects `mrelease` indices outside `0..7`. For each valid index, it waits for a new release pulse on the corresponding DUT bit, then calls `ctrl_msync_advance` to advance NEMU's `msync` register. An earlier release for the same index cannot satisfy this wait.

To pass, NEMU must halt normally (`ctrl_status == 6`), issue at least one AMU command, and have every command accepted by the DUT. All writeback comparisons must pass. The success message starts with `nemu-ctrl: ok`.

## Run a custom image

`make ctrl-workloads` always runs the bundled program. To run another flat binary image, build the regular `TestTop` simulator for your backend and invoke its Control runner directly. The examples below use the default Control library.

### Verilator

```bash
make BACKEND=verilator TOP=TestTop build
build/verilator/cute_nemu_ctrl_runner \
  --nemu-ctrl "$PWD/third_party/NEMU/build/riscv64-nemu-interpreter-so" \
  --workload /path/to/workload.bin \
  --command-timeout 4096 --release-timeout 10000 \
  --log "$PWD/build/nemu-ctrl.log"
```

`--load-addr` defaults to `0x80000000`. Changing it affects only the image location. The PC still starts at the reset vector `0x80000000`. The optional `--log` flag writes a plain-text diagnostic log with AMU events, bytes from loaded rows, and store snapshots. Matching results produce a single `Result` block. Mismatches produce separate `DUT Result` and `REF Result` blocks, and the log retains failed comparisons.

### VCS

```bash
make BACKEND=vcs TOP=TestTop build
build/vcs/nemu-ctrl/simv \
  +CUTE_NEMU_CTRL="$PWD/third_party/NEMU/build/riscv64-nemu-interpreter-so" \
  +CUTE_WORKLOAD=/path/to/workload.bin
```

VCS uses a separate Control simulator and always loads the image at `0x80000000`. When you run `make BACKEND=vcs ctrl-workloads`, the log is in `build/vcs/runs/nemu.ctrl.smoke/simulation.log`.

### Timeouts

Both backends measure timeouts in DUT cycles. Verilator uses runner arguments and VCS uses environment variables:

| Wait condition | Default cycles | Verilator | VCS |
| --- | ---: | --- | --- |
| The DUT accepts one AMU command | `4096` | `--command-timeout` | `CUTE_NEMU_CTRL_COMMAND_TIMEOUT` |
| An `mrelease` or matrix store completes | `10000` | `--release-timeout` | `CUTE_NEMU_CTRL_RELEASE_TIMEOUT` |
