# cute-test

This is a standalone C++ verification project for CUTE's generated `TestTop`. The generated Verilator model is kept in a model target, while the clock/reset loop, protocol agents and tests are ordinary C++ targets.

## Requirements

- A CUTE checkout containing `src/test/scala/TestTop.scala` and initialized
  submodules.
- Mill, CMake, a C++17 compiler, and Verilator available on `PATH`.
- GoogleTest is optional; set `CUTE_TEST_BUILD_TESTS=OFF` when it is
  unavailable.

Generated RTL and all C++ build artifacts stay inside this project's `build/`
directory. Mill still maintains its normal incremental cache in the CUTE
checkout while elaborating `TestTop`.
`CUTE_TEST_MILL_HOME` defaults to `HOME` and is also passed as the JVM
`user.home`, which keeps Mill/firtool working on hosts where account lookup is
unavailable.

## Quick start

Point `CUTE_PATH` at a CUTE checkout and run from the `cute-test` root:

```bash
make CUTE_PATH=/path/to/CUTE test
```

The command generates split SystemVerilog under `build/rtl/` when the CUTE
Scala inputs change, configures CMake under `build/cmake/`, invokes Verilator,
and runs the test suite. Run `make CUTE_PATH=/path/to/CUTE rtl-force` to force
regeneration. The C++ wrapper uses
the current `TestTop` configuration and its `slave_port_0` as a 32-byte
TileLink memory port.

The external test top must expose CUTE's TileLink user metadata. In particular,
`A.user.AmeIndex`, `D.user.AmeIndex`, and the matrix-ingress `sourceId` must
preserve the complete 64-bit LocalMMU `RequestSourceID`; reducing it to the
external TileLink source width loses the allocation tag used to retire loader
requests. Backend-neutral Gets are completed through the matrix ingress using
that `A.user.AmeIndex`. The matrix channel is recovered from the TLXbar source
prefix; the current eight-bank TestTop mapping is `7 - (a_source >> 2)`.

The standalone smoke runner is available as `build/cmake/cute_sim`;
run `cute_sim --help` for cycle, seed and VCD options.

Normal builds do not enable Verilator coverage instrumentation. Tests drive the
generated model only through `TestTop` ports; they do not depend on or modify
Verilator-generated internal state. To collect and merge RTL
line/toggle/expression/FSM coverage:

```bash
make CUTE_PATH=/path/to/CUTE coverage
```

This builds Verilator with coverage instrumentation, runs every discovered
GoogleTest plus the smoke workload, and writes a unique coverage shard for
each test process. After all tests finish, the shards are merged into one
overall result. LCOV data is emitted at
`build/cmake/coverage/cute.info`, and writes source annotations under
`build/cmake/coverage/annotated/`. The LCOV line metric covers
synthesizable RTL: generated blocks guarded by `` `ifndef SYNTHESIS `` remain
active during tests (so assertions still catch failures) but are excluded from
the line-coverage denominator. The lower-level equivalent is:

```bash
make CUTE_PATH=/path/to/CUTE rtl
cmake -S . -B build/cmake \
  -DCUTE_RTL_DIR="$PWD/build/rtl" -DCUTE_COVERAGE=ON
cmake --build build/cmake
cmake --build build/cmake --target cute_coverage_clean
ctest --test-dir build/cmake --output-on-failure
cmake --build build/cmake --target cute_coverage
```

Each completed `cute_coverage` merge appends its line-coverage result to
`build/cmake/coverage-history.csv`, making coverage changes across test
additions easy to plot or inspect.

## Remote VCS regression and coverage

VCS is run on the shared EDA host rather than on the local machine. Generate
the RTL first, then use the VCS targets from this repository root:

```bash
make CUTE_PATH=/path/to/CUTE rtl
make vcs-test
make vcs-coverage
```

To run the CUTE + L2 top, select it consistently for RTL generation and the
VCS regression.

```bash
make CUTE_PATH=/path/to/CUTE CUTE_TEST_TOP=TestTopWithL2 rtl
make CUTE_TEST_TOP=TestTopWithL2 vcs-test
```

The L2 regression runs the backend-neutral cases in `cases/`. VCS coverage and
the NEMU golden mode are not supported for `TestTopWithL2` yet.

By default, `vcs-test` compiles `TestTop` in 64-bit VCS and runs every
discovered JSON sequence test point in `cases/` and `vcs/cases/`.
`vcs-coverage` repeats that full regression with VCS line, condition, toggle,
and FSM coverage enabled, then invokes URG.
Per-test simulator logs are kept under `build/vcs/{test,coverage}/logs/`; a
VCS `$fatal`, an unsuccessful simulator invocation, or a missing test
completion result fails the make target.

Both remote regressions run cases through a bounded worker pool (eight workers
by default). Set `CUTE_VCS_RUN_JOBS` to fit the shared host and available VCS
licenses:

```bash
make CUTE_VCS_RUN_JOBS=4 vcs-test
make CUTE_VCS_RUN_JOBS=4 vcs-coverage
```

Coverage workers run from separate directories and write a separate VDB under
`build/vcs/coverage/vdb/` for each case. After every case completes, URG merges
those VDBs into the dashboard, so no two simulators write the same coverage
database concurrently.

VCS coverage is scoped by [`vcs/cute_coverage.hier`](vcs/cute_coverage.hier)
to the `CUTEV2Top` subtree (`cute_vcs_tb.dut.cute`) and the `Cute2TL` subtree
(`cute_vcs_tb.dut.cute_tl`) only. `TestTop`, `TLFragmenter`, `TLWidthWidget`,
`Repeater`, the VCS testbench, and other integration/library IP are excluded
from the coverage numerator and denominator. The same whitelist is passed to
VCS with `-cm_hier` and URG with `-hier`.

Before coverage compilation, the runner copies generated RTL to
`build/vcs/coverage/rtl/` and adds paired `//VCS coverage off/on` pragmas
around every firtool-emitted `` `ifndef SYNTHESIS`` block. The source under
`build/rtl/` is not changed. Assertions, diagnostics, and random-initialization
helpers remain compiled and active during simulation, but all non-synthesis
code is removed from the line, condition, toggle, and FSM coverage numerator
and denominator.
The staging step fails if it cannot find the expected non-synthesis blocks or
produces unbalanced pragmas.

URG also loads [`vcs/fsm_exclusions.el`](vcs/fsm_exclusions.el). The FSM policy
does not count transitions that require an intermediate runtime reset, active
states syntactically returning to task initialization even though new tasks are
accepted only while idle. Normal task-completion transitions back to idle remain
covered. VCS Q-2020.03-SP2 does not reject a stale EL checksum, so
[`vcs/fsm_exclusions.sha256`](vcs/fsm_exclusions.sha256) binds the policy to the
six generated RTL modules before coverage compilation; regenerate and review
both files after RTL elaboration. The raw per-case VDBs are
unchanged because exclusions are applied only while URG builds the report.
After URG finishes, the runner also requires the seven reviewed FSMs to
contain exactly 32/32 effective transitions. RTL or policy drift therefore
fails `vcs-coverage` instead of silently changing the denominator.

The targets connect to `$(USER)@172.28.10.101` by default (override with
`CUTE_VCS_REMOTE=user@host`; set `CUTE_VCS_USER` to change only the username).
Each remote invocation loads
`synopsys/vcs/Q-2020.03-SP2` followed by `license` before starting VCS. The
coverage dashboard is written to:

```text
build/vcs/coverage/report/dashboard.html
```

To run one sequence point while developing a test:

```bash
make CUTE_VCS_CASE=cases/my-case.json vcs-case
```

If GoogleTest is installed in a non-standard prefix, point CMake at it:

```bash
make CUTE_PATH=/path/to/CUTE rtl
cmake -S . -B build/cmake \
  -DCUTE_RTL_DIR="$PWD/build/rtl" \
  -DCMAKE_PREFIX_PATH=/path/to/gtest
cmake --build build/cmake
ctest --test-dir build/cmake --output-on-failure
```

To build VCD support, use `make CUTE_PATH=/path/to/CUTE test CUTE_TEST_TRACE=ON`. The test
library can then be constructed with a non-zero wave range in `EmuConfig`.

Build parallelism defaults to the smaller of available CPUs and memory, capped
at 16. CTest parallelism is capped at 128. Resource-constrained or shared hosts
can override both independently:

```bash
make CUTE_PATH=/path/to/CUTE test CUTE_TEST_JOBS=4 CUTE_TEST_RUN_JOBS=8
```

## Extending a test

`CuteEmu::cycle()` owns the clock and protocol ordering. Tests should enqueue
an `AmuCtrl` or `MatrixData` through `CuteAgent`, preload bytes through
`MemoryModel::load`, and use `run_until` with an explicit timeout. A pending
transaction is held until the DUT asserts `ready`; this prevents tests from
accidentally dropping a Decoupled transfer.

The generated Verilator field names are isolated in `cute_agent.cpp` and
`memory_model.cpp`. If `TestTop` changes its IO bundle, update those bindings
without changing the test-facing API.

## JSON operation sequences

Put a JSON v1 case in `cases/`. CMake discovers every `*.json`
file in that directory and creates one `sequence.<file-name>` CTest for it;
re-run CMake (or `make test`) after adding a file. Run one case directly
with:

```bash
build/cmake/cute_sequence_runner --case cases/my-case.json
```

The runner also accepts `--coverage-file PATH`. Registered CTest cases use a
case-specific base path automatically, preventing coverage shard collisions
when isolated processes report the same PID.

Each case resets once, sends the operations in order without an intermediate
reset, and waits for each Decoupled AMU command to be accepted. A case can then
wait for a cumulative `mrelease` mask and for the task window to become idle as
an explicit completion condition. The runner requires busy to be observed
before accepting idle, so a scheduler-local release cannot finish a case while
older work is still running. The completion timeout is only an upper bound: the
case stops as soon as both conditions hold. A post-completion drain can still be requested explicitly, while
cases without a completion condition retain the 128-cycle legacy drain.

```json
{
  "version": 1,
  "name": "load-compute-store",
  "command_timeout": 64,
  "drain_cycles": 0,
  "memory_response_latency": 0,
  "memory_response_source_delay": 0,
  "completion": {"release_mask": "0x200", "timeout": 20000, "task_idle": true},
  "memory_init": [
    {"address": "0x1000", "bytes": [90, 90, 90, 90]},
    {"address": "0x2000", "bytes": [165, 165, 165, 165]}
  ],
  "operations": [
    {"type": "lsu", "target": "a", "matrix": 0, "address": "0x1000",
     "stride": 64, "rows": 128, "columns": 64},
    {"type": "lsu", "target": "b", "matrix": 1, "address": "0x2000",
     "stride": 128, "rows": 64, "columns": 128},
    {"type": "mzero", "matrix": 6},
    {"type": "mma", "source_a": 0, "source_b": 1, "destination": 2},
    {"type": "lsu", "store": true, "target": "acc", "matrix": 2,
     "address": "0x3000", "stride": 512, "rows": 128, "columns": 128,
     "element_width": 2},
    {"type": "release", "sync_read": 9}
  ]
}
```

`memory_response_latency` delays each memory response by the requested number
of cycles. Reads return their 64-byte payload through TestTop's matrix ingress,
as required by CUTE2TL; writes return a normal TileLink D acknowledgement.
It defaults to zero and is useful for creating multiple
outstanding requests so source-ID tables and backpressure paths are exercised.
`memory_response_source_delay` adds a deterministic delay multiplied by the
TileLink source ID. With multiple outstanding sources this creates legal
cross-source reordering while preserving response order within each source.

`memory_expect` is an optional array of final-memory checks. Each entry has an
`address` and a non-empty `bytes` array. After the sequence reaches its
completion condition and drains, both the Verilator runner and the VCS DPI
runner compare those bytes with the TileLink memory image and fail on the first
mismatch.

```json
"memory_expect": [
  {"address": "0x2000", "bytes": [18, 52, 86, 120]}
]
```

All numbers may be JSON integers; address and mask fields may also be
`0x`-prefixed strings. The parser rejects unknown fields, missing required
fields, bad enum values, and out-of-range values so malformed generated cases
do not silently change the stimulus. The root fields are `version` (always
`1`), `name`, `operations`, and optional `memory_init`, `memory_expect`, `command_timeout`
(default `64`), `drain_cycles`, `expect_release_mask`, `completion`,
`transport`, `events`, and `coverage_goals`.
`drain_cycles` defaults to `0` when `completion` is present and to `128`
otherwise. A `completion` object requires a non-zero `release_mask` and a
positive `timeout`; `task_idle` defaults to `true`. The release mask identifies
the sequence while task-idle detection proves that queued and issued work has
retired. Set `task_idle` to `false` only when testing release signaling itself.

Memory initializers accept either a literal `bytes` array or a non-empty byte
`pattern` plus `size`; the latter repeats the pattern to the requested size and
is convenient for large generated matrices. Pattern expansion is limited to
16 MiB per initializer.

### VCS external-transport stimulus

The normal JSON sequence format remains backward compatible: omitting every
field in this section produces always-ready memory behavior with matrix-ingress
read data and normal-D write acknowledgements. The following optional fields add legal, request-derived
external timing for the VCS DPI runner:

```json
"transport": {
  "a_stalls": [{"before_request": 0, "cycles": 4}],
  "responses": [{"request_index": 1, "delay": 127}],
  "matrix_responses": [{
    "request_index": 0,
    "delay": 128,
    "data": {"pattern": [0, 0, 0, 0], "size": 64}
  }]
},
"events": {
  "reset": [{"after_a_fire": 2, "cycles": 3,
             "cancel_outstanding_responses": true}]
},
"coverage_goals": ["a_stalled", "matrix_response_raced"]
```

- `transport.a_stalls` holds external `a_ready` low for `cycles` cycles
  before the accepted A request indexed by `before_request`.
- `transport.responses` changes only the response latency of the accepted A
  request indexed by `request_index`; it retains the request's real source,
  opcode-derived D type, and memory payload. This can create legal
  cross-source reordering.
- `transport.matrix_responses` is only valid for a real Get. It suppresses
  that Get's ordinary D response and returns exactly 64 bytes through
  TestTop's matrix ingress. The source is copied from the accepted
  `A.user.AmeIndex`; the channel is decoded from TLXbar's reversed source
  prefix. A normal and matrix response rule cannot target the same request.
- `events.reset` asserts both TestTop reset inputs after the requested number
  of accepted A transfers. Outstanding responses are cancelled by default;
  set `cancel_outstanding_responses` to `false` to retain them.
- `coverage_goals` turns a directed interface condition into a self-checking
  test. Supported goals are `a_stalled`, `cross_source_reordered`,
  `matrix_response_seen`, `matrix_response_raced`, `runtime_reset_seen`, and
  `reset_with_outstanding_seen`.

The VCS-only cases that use these external timing controls live in
`vcs/cases/`, and are included automatically by `make vcs-test` and
`make vcs-coverage`. They are intentionally outside `cases/`: the local
Verilator sequence executor uses the same backend-neutral matrix-read memory
model but does not silently ignore a VCS external timing contract. Existing JSON cases in
`cases/` run unchanged on both runners.

Supported operations are:

- `release`: required `sync_read` in `[0, 31]`.
- `lsu`: required `target` (`a`, `b`, or `acc`), `matrix`, and `address`;
  optional `store`, `transpose`, `rows`, `columns`, `stride`, and
  `element_width`.
- `mzero`: required destination `matrix`; its low two bits select the physical
  register and bit 2 selects A-register or accumulation-register zeroing.
- `mma`: required `source_a`, `source_b`, and `destination`; optional `m`,
  `n`, `k`, type fields, `is_fp`, `saturate`, and `rounding_mode`.
- `raw_amu_ctrl`: compatibility escape hatch with required `op` (`0..3`) and
  exactly five 32-bit `words`. Use it only until a semantic operation is added.

Every operation accepts an optional `label`, included in executor failure
messages. JSON sequence cases provide protocol/scheduler checks plus optional
byte-exact final-memory checks through `memory_expect`. Use the C++ `Scoreboard`
API for custom reference-model checks.

The GoogleTest suite covers reset repetition, cycle/timeouts, valid AMU control
traffic, Decoupled back-pressure bookkeeping, matrix payload retention,
TileLink Get/PutFull/PutPartial behavior, unsupported opcodes, sparse memory,
and scoreboard success/failure/custom-checker paths. Each GoogleTest case is
registered separately with CTest. The dependency-free self test covers the
same major interfaces when GoogleTest is unavailable. It is omitted from the
instrumented CTest pass because those checks duplicate the GoogleTest coverage
while creating several additional, expensive Verilator contexts.

The C++ regression deliberately has no Verilator white-box path. A CTest guard
rejects generated internal headers and `rootp`/`__PVT__` access. Internal
coverage conditions must be reached with legal port-level stimulus; when an
external completion or memory oracle cannot prove the condition, use a
read-only VCS bind/hierarchical monitor and a self-checking `coverage_goals`
entry.

## Result checking

`CuteEmu::scoreboard()` exposes two extension points. `expect_memory()` checks
the bytes written by CUTE at a result address. A reference model can implement
`ResultChecker::check(const MemoryReader&)` or register a callback through
`Scoreboard::add_checker()`. `MemoryReader` is shared by the Verilator and VCS
memory adapters, so byte expectations and custom checkers do not depend on the
simulator. Call `emu.check_results()` after the completion condition; the
wrapper does not assume a matrix format or a particular numerical tolerance.

### NEMU golden wrapper

The optional `cute_nemu_golden_model` library loads a golden-model shared
object through the C ABI declared in
`include/cute_verification/nemu_golden_model_api.h`. The provider receives
decoded LSU, MMA, mzero, and release parameters and must execute each operation
synchronously. This is a direct computation path; it does not use NEMU
reference, differential-testing, or controller modes.

Golden memory accesses use the registered callbacks and preserve the full
48-bit CUTE address. Only one NEMU model may be initialized in a process because
the underlying NEMU state is process-global. Raw `amu_ctrl` operations are
rejected because they do not carry decoded semantic parameters. For `op=3`,
the wrapper mirrors the task controller's arithmetic decode: raw mzero is
forwarded to NEMU and unrecognized NopLike task-window stimulus is ignored.

### NEMU ctrl stimulus (`nemu-ctrl`)

An alternate stimulus path loads a `CONFIG_SHARE_CTRL` NEMU shared library,
runs a guest **workload image**, and turns each AMU control
callback into DUT `AmuCtrl` traffic. Success requires a clean NEMU halt
(`ctrl_status==6`) and accepted callback commands. On each guest `mrelease`,
the host waits for the DUT `mrelease` bit and calls `ctrl_msync_advance`.

Before dispatching each matrix load, the runner copies the rows touched by
that operation from NEMU PMEM into the TestTop memory model. `nemu-ctrl-run`
rejects `TestTopWithL2`: updating its backing memory without a coherent L2
invalidation could leave stale cache lines visible to CUTE.

Matrix stores are not copied because their destination must be produced by the
DUT. After NEMU completes the corresponding store, the runner compares the DUT
writeback bytes against NEMU's bytes for every affected row; a mismatch reports
the address and both byte values and fails the run.

```sh
make nemu-ctrl
make CUTE_PATH=/path/to/CUTE nemu-ctrl-smoke
```

`make nemu-ctrl` selects `riscv64-matrix-xs-ctrl_defconfig` and writes
`third_party/NEMU/build/riscv64-nemu-interpreter-so`. The smoke assembles
`workloads/nemu_ctrl_smoke.S` into a raw binary at `0x80000000` and runs
`cute_nemu_ctrl_runner`. It loads both A and B before multiplying, then checks
the DUT's C writeback against NEMU. VCS also rejects unknown bits in accepted
TileLink writes instead of interpreting them as ones.

To drive an arbitrary raw guest image (still loaded at `0x80000000`):

```sh
make CUTE_PATH=/path/to/CUTE NEMU_CTRL_WORKLOAD=/path/to/workload.bin nemu-ctrl-run
```

For a machine-readable diagnostic record of the NEMU AMU stream and matrix
data, set `NEMU_CTRL_LOG` (or pass `--log` to the built runner):

```sh
make CUTE_PATH=/path/to/CUTE \
  NEMU_CTRL_WORKLOAD=/path/to/workload.bin \
  NEMU_CTRL_LOG=/tmp/nemu-ctrl.jsonl nemu-ctrl-run
```

The plain-text file records each AMU event, NEMU bytes copied for matrix loads,
and matrix store snapshots using the same `DUT Result` / `REF Result` block
format used by XSAI difftest. When DUT and REF bytes are identical, the log
uses one `------ Result ------` block; differing data is printed as separate
`DUT Result` and `REF Result` blocks. Logging is disabled by default, and a
failed store comparison is still included in the log.

The default backend is Verilator. Select the existing remote VCS flow without
changing the make target by setting `BACKEND_VCS=1`:

```sh
make CUTE_PATH=/path/to/CUTE BACKEND_VCS=1 \
  NEMU_CTRL_WORKLOAD=/path/to/workload.bin nemu-ctrl-run
```

The VCS path builds its NEMU shared library and `fixdep` helper in separate,
toolset-named remote-compatible directories with `devtoolset-11` (GCC 11.2,
the closest toolset available on the VCS host to the local GCC 13 toolchain).
This keeps the local Verilator NEMU build untouched and avoids requiring a
newer glibc on the VCS host. Override `NEMU_CTRL_VCS_TOOLSET` if the remote
toolset changes.

The Verilator runner allows up to 4096 DUT cycles for one AMU command by default.
Override this per run with `NEMU_CTRL_COMMAND_TIMEOUT`; use
`NEMU_CTRL_RELEASE_TIMEOUT` for the DUT `mrelease` wait.
The VCS runner executes NEMU on a host thread and pauses simulation time
between callbacks, so guest scalar/vector work does not consume DUT cycles.
It builds its NEMU shared library in
`third_party/NEMU/build/vcs-ctrl-devtoolset-11`; the Verilator library in the
normal NEMU build directory is left unchanged.

Build the bundled direct provider independently with:

```sh
make nemu-golden
```

This selects `riscv64-matrix-xs-golden_defconfig` and writes
`third_party/NEMU/build/riscv64-nemu-golden-so`. It does not select
`SHARE_REF` or `SHARE_CTRL`. To build the provider together with the local
runner and execute both the provider-level and RTL integration smokes, use:

```sh
make CUTE_PATH=/path/to/CUTE nemu-golden-smoke
```

Run every backend-neutral JSON case with the NEMU provider enabled with:

```sh
make CUTE_PATH=/path/to/CUTE nemu-golden-test
```

The default backend is Verilator. Select the remote VCS runner without changing
the cases or golden provider with:

```sh
make CUTE_PATH=/path/to/CUTE BACKEND=vcs nemu-golden-test
```

The VCS mode builds one DPI-enabled simulator, runs only the backend-neutral
cases under `cases/`, and passes the same NEMU provider to every simulator
process. `CUTE_VCS_REMOTE` and `CUTE_VCS_RUN_JOBS` have the same meaning as for
`vcs-test`; ordinary `vcs-test` runs remain golden-free.

Generated RTL `printf` output is disabled in both Verilator and VCS builds;
RTL assertions and fatal diagnostics remain enabled. Local Verilator debug
prints can be restored temporarily with `CUTE_TEST_RTL_PRINTF=ON`.

When CMake is configured with `CUTE_BUILD_NEMU_GOLDEN_PROVIDER=ON` or a
prebuilt `CUTE_NEMU_GOLDEN_LIBRARY`, every `sequence.*` CTest automatically
receives `--nemu-golden`. The standalone runner still enables golden checking
explicitly with that option; without it, existing cases behave as before. For
example:

```sh
build/cmake/cute_sequence_runner \
  --case cases/nemu_golden_smoke.json \
  --nemu-golden third_party/NEMU/build/riscv64-nemu-golden-so
```

The runner initializes callback-backed sparse memory from `memory_init`, sends
the decoded operations to NEMU in sequence order, and turns every golden store
row into an existing `Scoreboard::expect_memory()` check. Comparison is
byte-exact, and the runner prints the number of compared store rows. A case
with no store still executes both models but has no functional result
observation.

The bundled provider currently implements regular and transposed e8/e16/e32/e64
LSU, mzero, release, and u8/i8 MMA with an i32 destination. Floating-point MMA
and e4 LSU report an explicit unsupported-operation error. See
`NEMU_GOLDEN_ANALYSIS.md` for the latest full-regression classification and
known DUT/NEMU disagreements.
