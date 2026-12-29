# Verilator backend

## Running and debugging

### Record waveforms

```bash
make case CASE=stimuli/cases/shared/int_mma.json TRACE=ON \
  CUTE_WAVE_BEGIN=0 CUTE_WAVE_END=1000 CUTE_WAVE_FILE="$PWD/build/int_mma.vcd"
```

`TRACE=ON` compiles VCD support into the model. The JSON runner opens the waveform file only when `CUTE_WAVE_BEGIN` is set. Cycle numbering starts at the initial reset. `CUTE_WAVE_END` defaults to `EmuConfig::max_cycles` (`100000`), and `CUTE_WAVE_FILE` defaults to `cute.vcd` in the run directory. Record one case at a time with `make case` to keep concurrent tests from writing to the same file.

To investigate a command timeout, start with `CUTE_DEBUG_SEQ=1 make case CASE=stimuli/cases/shared/int_mma.json`. The output shows when commands are issued and accepted, when tasks become busy or idle, and how the release mask changes. Add `RTL_PRINTF=ON` for internal RTL debug output.

## Coverage

```bash
make coverage SUITE=shared
```

Regular builds disable coverage instrumentation. `make coverage` builds a separate instrumented model in `build/verilator-coverage/`, removes coverage files and reports from the previous run, runs the selected CTest cases, and merges the results with `verilator_coverage`.

Each JSON case has its own base path, `coverage.dat.<CTest-name>`. The simulator appends the process ID and instance number to prevent concurrent writes from colliding. When invoking the instrumented `cute_sequence_runner` directly, use `--coverage-file` to set the base path. The merge script collects `coverage.dat` and `coverage.dat.*` from the top level of the coverage build directory.

| File or directory (relative to `build/verilator-coverage/`) | Contents |
| --- | --- |
| `coverage/cute-merged.dat` | Merged raw Verilator data, including line, branch, toggle, and expression coverage. FSM records depend on the Verilator version and which state machines it recognizes in the RTL. |
| `coverage/annotated/` | RTL source annotated with raw coverage data to help locate uncovered code. |
| `coverage/cute.info` | Normalized LCOV data. Line counts exclude generated non-synthesizable code. |
| `coverage-history.csv` | Each merge appends a timestamp, covered line count, total line count, and percentage so you can measure the effect of adding tests. |

The [LCOV normalization script](../../cmake/normalize_lcov.cmake) removes `` `ifndef SYNTHESIS `` blocks from the line records and recalculates `LF` and `LH` for each file. This filter affects only LCOV line statistics. The raw data and annotated source remain intact. [VCS coverage](vcs.md#coverage) also restricts the hierarchy it measures, so **the percentages from the two backends are not directly comparable**.

With an existing instrumented build, you can rerun and merge a subset of registered cases. Clear old coverage files first to keep other suites out of the results:

```bash
cmake --build build/verilator-coverage --target cute_coverage_clean
ctest --test-dir build/verilator-coverage -L '^shared$' --no-tests=error --output-on-failure
cmake --build build/verilator-coverage --target cute_coverage
```

## Framework self-tests and C++ extensions

Make runs only RTL suites by default. `make test BUILD_TESTING=ON` also registers framework self-tests, which require Python 3.7 or later. When you configure CMake directly, `BUILD_TESTING` defaults to enabled. GoogleTest is optional. If it is installed outside the default search path, use:

```bash
make test BUILD_TESTING=ON CMAKE_ARGS=-DCMAKE_PREFIX_PATH=/path/to/gtest
```

When GoogleTest is available, CTest registers each [GoogleTest case](../../tests/verilator/cute_unit_test.cpp) individually for `TestTop`. These tests cover reset, timeouts, backpressure, matrix payloads, TileLink memory accesses, and the scoreboard. Regular `TestTop` builds also include `cute_self_tests`, which runs without GoogleTest. Coverage builds skip these duplicate checks.

### Drive ports

- Call `reset()` on [`CuteEmu`](../../include/cute_emu.h) to reset the DUT. `cycle()` drives inputs, samples handshakes, and advances the clock. When waiting with `run_until(predicate, timeout)`, set an explicit timeout and check both the return value and `emu.error()`.
- Preload data with `emu.memory().load(address, bytes)`. In a handwritten C++ test for `TestTop`, call `emu.memory().set_matrix_read_responses(true)` to return Get data through the matrix ingress as the JSON runner does.
- Submit an `AmuCtrl` with `emu.agent().send_amu_ctrl(command)`. On `TestTop`, you can also supply `MatrixData` manually with `provide_matrix_data(data)`. Each channel holds one pending item. A submission returns `false` if the channel is occupied or a release selects an [unavailable synchronization register](cases.md#synchronization-registers). After a successful submission, the agent holds `valid` and the payload stable until the `ready` handshake. Use `has_pending_amu_ctrl()` to determine whether the DUT has accepted the command.
- When the I/O bundle changes, check the [control agent](../../src/verilator/cute_agent.cpp), [TileLink bindings](../../src/verilator/memory_model.cpp), or [CHI bindings](../../src/verilator/chi_sn_model.cpp). Drive stimuli through the top-level ports. The `no_verilator_whitebox` self-test rejects generated internal headers and access through `rootp` or `__PVT__`.

### Check results

After the task completes and drains, call `emu.check_results()` and inspect the returned `passed` and `message` fields. Command acceptance confirms only that the handshake succeeded. Follow the order in the [JSON runner](../../src/verilator/sequence_main.cpp): register expectations, execute the sequence, then check results.

- `emu.scoreboard().expect_memory(address, bytes)` registers byte-by-byte expectations for deterministic writeback data. With L2, the comparison includes writes observed by the boundary probe.
- `emu.scoreboard().add_checker(...)` registers a callback or an object implementing `ResultChecker::check(const MemoryReader&) const`. The checker returns a `ScoreboardReport`. Keep any registered object alive through the result check. Callbacks read the raw `MemoryReader` and define the matrix layout and numerical tolerances they need.

Both backends share [`Scoreboard`](../../include/scoreboard.h) and [`MemoryReader`](../../include/memory_reader.h), so you can reuse the same checker in the C++ wrapper and VCS DPI.
