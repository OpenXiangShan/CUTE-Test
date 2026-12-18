# NEMU co-verification

| Mode | Stimulus source | When results are checked | Supported top-level modules |
| --- | --- | --- | --- |
| Golden | The DUT and reference model execute the same [JSON sequence](cases.md). | At the end of the sequence, the runner compares the final bytes in all regions written by matrix stores. | Verilator supports both top-level modules. VCS requires `TestTop`. |
| [Control](workloads.md) | NEMU runs an RV64 bare-metal image. AMU callbacks drive the DUT. | The runner synchronizes each matrix writeback and `mrelease` individually. | Both backends require `TestTop`. |

## Build

Run `make init` from the repository root to initialize the submodules. Then run the build command for the selected mode.

| Build command | NEMU configuration | Default shared library (relative to `third_party/NEMU/build/`) | Variable for a prebuilt library |
| --- | --- | --- | --- |
| `make nemu-golden` | `riscv64-matrix-xs-golden_defconfig` | `riscv64-nemu-golden-so` | `NEMU_GOLDEN_LIB` |
| `make nemu-ctrl` | `riscv64-matrix-xs-ctrl_defconfig` | `riscv64-nemu-interpreter-so` | `NEMU_CTRL_LIB` |

Both targets invoke `third_party/NEMU/Makefile` directly. They share NEMU's `.config` and `build/` directory and reapply the configuration when switching modes. The adapters and runners build with the simulator. `test`, `case`, and `ctrl-workloads` load the shared library at runtime, so build it in advance or specify the path to an existing library.

## Golden comparison

```bash
make nemu-golden
make case CASE=tests/data/nemu_golden_smoke.json NEMU=golden

# Enable comparison for every JSON case in the selected suite
make test SUITE=shared NEMU=golden

# Use VCS with a prebuilt Golden library
make BACKEND=vcs case CASE=tests/data/nemu_golden_smoke.json \
  NEMU=golden NEMU_GOLDEN_LIB=/path/to/golden.so
```

`NEMU` defaults to `off`. `NEMU=golden` applies to `test`, `case`, and `coverage` and changes only the runtime arguments. It neither registers duplicate CTest cases nor automatically filters out operations the reference model does not support.

### Interpreting results

1. The runner uses `memory_init` to initialize a separate sparse reference memory. Unwritten bytes read as zero. NEMU accesses this memory through read and write callbacks that preserve the full 48-bit CUTE address.
2. The reference model executes the decoded `lsu`, `mma`, `mzero`, and `release` operations synchronously and in order. The runner records the address, row count, stride, and row width of each store. For matrix B, it first swaps rows and columns to recover the memory layout, then applies transposition if `transpose` is set.
3. After all operations finish, the runner reads the **final contents** of each stored row from reference memory and registers them with `Scoreboard::expect_memory()`. After the DUT finishes and drains, the scoreboard checks these rows and the explicit JSON `memory_expect` entries byte by byte.

The success message `NEMU compared N store row(s)` reports how many rows the runner registered. The [integer smoke test](../../tests/data/nemu_golden_smoke.json) writes back 8 rows and exercises the entire comparison path. If `N` is `0`, Golden has checked no writeback data, even if both models finished execution.

### Interface and supported operations

[`cute_nemu_golden`](../../src/nemu/golden/nemu_golden_model.cpp) dynamically loads the reference library through the [C ABI](../../include/nemu_golden_model_api.h) and checks the ABI version. NEMU state is global to the process, so each process can have only one initialized Golden instance at a time. Separate CTest processes can run in parallel.

Supported operations change as NEMU evolves. Consult the documentation for your version of the NEMU library.

With `BUILD_TESTING=ON` and GoogleTest available, CTest uses test doubles to verify the shared library interface, memory comparisons, and the Verilator Control runner when available. The `nemu.golden.provider` self-test loads the real library only when Golden is enabled. See [Control workloads](workloads.md) for instructions on building and debugging bare-metal programs.
