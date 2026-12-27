# CUTE Test

English | [Chinese (Simplified)](README.zh-CN.md)

CUTE Test is an RTL simulation and verification framework for the CUTE matrix accelerator. It runs JSON instruction sequences and collects coverage with Verilator or Synopsys VCS. It also generates random test cases and integrates with NEMU to check results or run bare-metal workloads.

## Repository layout

- `include/` defines the public interfaces for simulation wrappers, protocol agents, sequence formats, and result checkers.
- `src/core/` implements the sequence parser, TileLink memory model, and scoreboard shared by both backends.
- `src/verilator/` and `src/vcs/` connect the framework to the Verilator model and the VCS/DPI testbench, respectively.
- `src/nemu/` provides the NEMU Golden and Control adapters.
- `stimuli/` contains verification inputs:
  - `cases/` contains JSON cases registered as RTL test suites.
  - `repro/` contains archived bug reproducers. Run them individually with `make case`. CTest excludes them from its suites.
  - `workloads/` contains bare-metal programs for NEMU.
- `tools/randgen/` generates, validates, and simulates random tests and reports the results.
- `tools/mxfp4_expected_memory/` computes MXFP4 reference results in software and checks expected writeback data.
- `tests/` contains unit and integration tests for the framework itself.
- `cmake/` contains scripts for building, running tests, and processing coverage data.
- `docs/` contains detailed usage guides.

The build generates CUTE RTL from the external source tree specified by `CUTE_PATH`. NEMU is available as a submodule at `third_party/NEMU`. Simulators, generated RTL, run logs, and coverage reports go under `build/`.

## Quick start

Install GNU Make, CMake 3.27 or later, a JDK, Mill, a C++ compiler, and your chosen simulator. The default backend, Verilator, requires a C++17 compiler. For VCS, configure the tools and license on the host where you will run the commands.

Check out CUTE separately, initialize its submodules, and manually create a `build` directory in that checkout. From the root of this repository, set `CUTE_PATH` to the CUTE checkout and run:

```bash
export CUTE_PATH=/path/to/CUTE
make test
```

This generates split SystemVerilog files and SRAM models as needed, builds the `TestTop` simulator, and runs the JSON cases in `stimuli/cases/shared/` through CTest. The default `Release` build optimizes simulation speed. To use a debugger, run `make test BUILD_TYPE=Debug`.

The examples below and in the reference guides assume that `CUTE_PATH` is set. You can also put frequently used settings in an `.envrc` file loaded by direnv.

## Known limitation

Verilator coverage collection can severely slow down simulation. Avoid enabling it for routine testing.

Upstream NEMU has yet to merge `nemu-golden`. `NEMU=golden` uses the prebuilt library at `third_party/riscv64-nemu-golden-so` by default, so you can skip `make nemu-golden` below.

## Common commands

```bash
# Run a single JSON file without registering it with CTest
make case CASE=stimuli/cases/shared/int_mma.json

# Record a VCD trace for one case using an absolute output path
make case CASE=stimuli/cases/shared/int_mma.json TRACE=ON \
  CUTE_WAVE_BEGIN=0 CUTE_WAVE_END=1000 CUTE_WAVE_FILE="$PWD/build/int_mma.vcd"

# Switch top-level modules or include VCS-specific interface stimuli
make TOP=TestTopWithL2 test
make BACKEND=vcs test SUITE="shared vcs" JOBS=4

# Rerun the selected suites in a separate coverage build directory
make coverage SUITE=shared
make BACKEND=vcs coverage SUITE="shared vcs"

# Optional: initialize the submodules, then build and use each NEMU library
make init
make nemu-golden
make case CASE=tests/data/nemu_golden_smoke.json NEMU=golden
make nemu-ctrl
make BACKEND=vcs ctrl-workloads
```

## Build options and outputs

| Make variable | Default | Description |
| --- | --- | --- |
| `BACKEND` | `verilator` | Choose `verilator` or `vcs`. Both run on the current host. |
| `TOP` | `TestTop` | `TestTop` uses TileLink. `TestTopWithL2` uses CHI and requires the corresponding `TestTopWithL2.scala`. |
| `SUITE` | `shared` | Select [RTL suites](docs/reference/cases.md). Separate multiple names with spaces, e.g. `SUITE="shared scale"`. |
| `JOBS` | `8` | Set parallelism for compilation and CTest. On shared hosts, lower this value to fit the available memory and license count. |
| `BUILD_TYPE` | `Release` | Set the CMake build type. Use `Debug` for debugging. |
| `BUILD_TESTING` | `OFF` | `ON` also enables framework self-tests. These require Python 3.7 or later. GoogleTest is optional. This setting leaves the RTL suites unchanged. |
| `TRACE` / `RTL_PRINTF` | `OFF` | `TRACE=ON` compiles VCD support into the Verilator model. `RTL_PRINTF=ON` restores RTL debug output. |
| `NEMU` | `off` | `golden` checks JSON results against the reference model. Verify functionality separately before collecting coverage. `ctrl-workloads` uses the Control library directly. |
| `CMAKE_ARGS` | Empty | Pass additional CMake arguments, e.g. `CMAKE_ARGS="-G Ninja -DCMAKE_CXX_COMPILER=/path/to/g++"`. Select the generator and compiler on the first configuration. |

`make rtl` generates only the RTL. Make regenerates the shared `build/rtl/` directory when the Scala inputs, `CUTE_PATH`, `TOP`, or `MILL_HOME` change. Use `make rtl-force` to force regeneration.

| Backend | Regular build | Coverage build | Main reports |
| --- | --- | --- | --- |
| Verilator | `build/verilator/` | `build/verilator-coverage/` | `coverage/cute.info`, `coverage-history.csv` |
| VCS | `build/vcs/` | `build/vcs-coverage/` | `report/dashboard.html` |

Report paths are relative to the corresponding coverage build directory. `make coverage` removes coverage files from the previous run, runs the selected tests, and tries to merge the data from the current run. If any tests fail, it still attempts to generate a report and then exits with a nonzero status. `make clean` deletes the entire `build/` directory, including reports and history.

## Reference guides

- [JSON test cases](docs/reference/cases.md): Write v1 sequences and select test suites.
- [Random test generation](docs/reference/randgen.md): Generate, run, validate, and archive random tests.
- [Execution and memory model](docs/reference/platform.md): Wait for task completion, check writebacks, and configure memory timing.
- [Verilator backend](docs/reference/verilator.md): Use the runner, capture waveforms, collect coverage, write C++ port-level tests, and use the scoreboard.
- [VCS backend](docs/reference/vcs.md): Run DPI regressions, drive external interfaces, find logs, and interpret URG coverage.
- [NEMU co-verification](docs/reference/nemu.md) and [Control workloads](docs/reference/workloads.md): Compare results with Golden, run bare-metal images, and diagnose writeback mismatches.
