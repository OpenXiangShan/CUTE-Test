# VCS backend

On an EDA host with a VCS license, set `CUTE_PATH` as described in the [quick start](../../README.md#quick-start). `BACKEND=vcs` uses the 64-bit VCS installation in the current environment. Coverage runs also require `urg` and `awk`. DPI uses the C++ compiler selected by CMake. On the first configuration, set `CXX=/path/to/g++` to select a compiler version compatible with the local VCS installation.

```bash
make BACKEND=vcs build
make BACKEND=vcs test SUITE="shared vcs" JOBS=8
make BACKEND=vcs case CASE=stimuli/cases/vcs/transport_matrix_priority.json
make BACKEND=vcs TOP=TestTopWithL2 test SUITE=shared
make BACKEND=vcs coverage SUITE="shared vcs"
```

Regular builds use `build/vcs/` and coverage builds use `build/vcs-coverage/`. If compilation fails, check `compile.log` first. Regression logs are in `runs/<CTest-name>/simulation.log`. The log for `make case` is in `runs/case/simulation.log`.

## VCS-specific stimuli

Add `transport`, `events`, or `coverage_goals` to the root object of a [JSON v1 sequence](cases.md#json-v1-example). Only the VCS `TestTop` DPI runner acts on these fields. The Verilator single-case runner can parse them but does not apply the stimuli or check the goals. Keep these cases in [`stimuli/cases/vcs/`](../../stimuli/cases/vcs/) and specify `BACKEND=vcs` even when running a single case.

In [this example](../../stimuli/cases/vcs/transport_matrix_priority.json), the matrix data for the first Get reaches `Cute2TL` in the same cycle as the final beat of the second Get's channel D response.

```json
{
  "transport": {
    "responses": [{"request_index": 1, "delay": 125}],
    "matrix_responses": [
      {"request_index": 0, "delay": 128, "data": {"pattern": [0, 0, 0, 0], "size": 64}}
    ]
  },
  "coverage_goals": ["matrix_response_seen", "matrix_response_raced"]
}
```

Request indices start at `0` and follow the order of actual TileLink channel A handshakes. Each beat consumes one index. Responses use the source ID of the accepted request.

| Field (all arrays) | Rules |
| --- | --- |
| `transport.a_stalls` | For example, `{"before_request": 0, "cycles": 4}` drives `a_ready` low before the first request handshake, stalling for a total of 4 cycles with `a_valid` asserted. See the [backpressure example](../../stimuli/cases/vcs/transport_a_backpressure.json). |
| `transport.responses` | Set `request_index` and `delay` to use a regular channel D response. A Get reads memory and returns data through D in place of the default matrix ingress. A Put still receives the protocol acknowledgment. Use different delays to cause [reordering across sources](../../stimuli/cases/vcs/transport_cross_source_reorder.json). |
| `transport.matrix_responses` | Only Get requests are eligible. After `delay` cycles, the runner returns `data` through the matrix ingress and sends no D response. Specify exactly 64 bytes of `data` using `bytes` or `pattern` with `size`. The runner reconstructs `sourceId` and the channel using the [TestTop mapping](platform.md#memory-and-response-timing). |
| `events.reset` | For example, `{"after_a_fire": 1, "cycles": 3}` asserts both reset inputs for 3 cycles after the first A handshake. Reset cancels outstanding responses by default. Set `cancel_outstanding_responses: false` to keep them. See the [runtime reset example](../../stimuli/cases/vcs/transport_runtime_reset.json). |

Each request can have at most one response rule. Regular and matrix responses are mutually exclusive. For resets, `after_a_fire` is the **count** of completed handshakes, whereas request indices start at zero.

`coverage_goals` defines pass criteria for the case. Missing any goal fails the case. The success log lists the goals met.

| Goal | Required observation |
| --- | --- |
| `a_stalled` | Channel A has `valid` high and `ready` low. |
| `cross_source_reordered` | Regular D responses from different sources arrive in a different order from their requests. |
| `matrix_response_seen` | The matrix ingress completes a handshake. |
| `matrix_response_raced` | The matrix ingress and channel D are valid in the same cycle. Simultaneous handshakes are optional. |
| `runtime_reset_seen` | An injected runtime reset has ended. |
| `reset_with_outstanding_seen` | Responses are still outstanding when a runtime reset starts. |

When adding checks, prefer port handshakes, completion conditions, and final memory contents. If a check requires internal signals, use VCS `bind` to add a read-only monitor and implement the corresponding goal and check in the [JSON parser](../../src/core/sequence_format.cpp) and [DPI runner](../../src/vcs/cute_vcs_dpi.cpp).

## Coverage

`make BACKEND=vcs coverage` enables line, condition, FSM, and toggle coverage (`line+cond+fsm+tgl`). Each RTL case gets its own copy of `runs/<CTest-name>/test.vdb`. After the regression, URG merges the VDBs produced by the current run. Even if some cases fail, the build still attempts to generate **`build/vcs-coverage/report/dashboard.html`**. In that case, `make` returns a nonzero exit status to report the regression failure.

VCS `-cm_hier` and URG `-hier` share a [hierarchy allowlist](../../src/vcs/policy/cute_coverage.hier). Coverage includes only the `cute_vcs_tb.dut.cute` (`CUTEV2Top`) and `cute_vcs_tb.dut.cute_tl` (`Cute2TL`) subtrees. Surrounding modules and the testbench are outside the measured hierarchy.

Before compilation, the [filter script](../../src/vcs/policy/exclude_nonsynth_coverage.awk) wraps firtool-generated `` `ifndef SYNTHESIS `` blocks in paired `//VCS coverage off` and `//VCS coverage on` directives. It edits only the copies in `build/vcs-coverage/rtl/`. Assertions and diagnostics remain active during simulation, while all four metrics exclude the non-synthesizable blocks.

### Optional FSM exclusions

`CUTE_VCS_FSM_EXCLUSIONS` is **off by default**. To reproduce the coverage policy for the reviewed RTL, enable it in the coverage build:

```bash
make BACKEND=vcs coverage SUITE="shared vcs" CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=ON
```

The [exclusion rules](../../src/vcs/policy/fsm_exclusions.el) remove two kinds of transitions: those triggered only by a runtime reset, and direct transitions from an active state to task initialization. The latter are unreachable because the controller accepts new tasks only when idle. Normal transitions back to idle after task completion still count. URG applies the rules through `-elfile` only when generating reports, preserving the raw VDBs.

To prevent URG from silently ignoring stale rules, the [validation script](../../cmake/vcs_fsm_policy.cmake) checks all 6 affected RTL modules against the [SHA-256 manifest](../../src/vcs/policy/fsm_exclusions.sha256) before compilation and merging. A mismatch fails the target. **Review the rules and checksums after every RTL update.**

### Update the FSM exclusions

After updating the RTL, run coverage once with FSM exclusions disabled on a host with VCS and its license configured. This gives you the FSM information and complete VDB for the current RTL:

```bash
make rtl-force
make BACKEND=vcs coverage SUITE="shared vcs" \
  CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=OFF
```

Use the data from this run in `build/vcs-coverage/` to export a new FSM exclusion template from VCS/Verdi. Compare it with `template.vdb/snps/coverage/db/shape/fsm.verilog.generated_config.txt` and the URG report. Manually verify which transitions fall outside the target workload. Keep the tool-generated module and FSM checksum fields and add only reviewed transitions to the `.el` file. Do not automatically exclude every missed transition. Use `generated_config.txt` to inspect the detected FSMs and transitions. URG requires a separate `.el` file.

The new template supplies the VCS/URG `CHECKSUM` for each module in the `.el` file. Compute `fsm_exclusions.sha256` from the corresponding generated RTL in `build/rtl/`:

```bash
(
  cd build/rtl
  awk '/^MODULE: / { print $2 ".sv" }' \
    ../../src/vcs/policy/fsm_exclusions.el |
    sort -u |
    xargs sha256sum
) > src/vcs/policy/fsm_exclusions.sha256
```

Confirm that the manifest and `.el` file list exactly the same modules, then rerun coverage with the rules enabled:

```bash
make BACKEND=vcs coverage SUITE="shared vcs" \
  CMAKE_ARGS=-DCUTE_VCS_FSM_EXCLUSIONS=ON
```

If the number of modules, FSMs, or excluded transitions changes, update the corresponding count checks in the FSM policy tests and reports.

## NEMU interface

To enable [Golden comparison](nemu.md) for a JSON sequence, run `make BACKEND=vcs case NEMU=golden CASE=tests/data/nemu_golden_smoke.json`. A regular `TestTop` build also produces a separate `build/vcs/nemu-ctrl/simv` for `make BACKEND=vcs ctrl-workloads` and [custom bare-metal images](workloads.md).
