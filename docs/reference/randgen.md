# Random test generation

`tools/randgen/` uses the Python standard library to generate CUTE JSON sequences from a profile and a seed. It supports batch simulation, result classification, validation, and failure archiving. Generated cases go under `build/randgen/`, outside `stimuli/cases/`, so CTest does not pick them up automatically.

## Quick start

Set `CUTE_PATH` as described in the [repository quick start](../../README.md#quick-start). Build the Verilator runner, then generate, check, and run a batch of cases:

```bash
make CUTE_PATH=/path/to/CUTE build
python3 tools/randgen/randgen.py gen --profile default --master-seed 123
python3 tools/randgen/randgen.py validate
python3 tools/randgen/randgen.py from-manifest --strict
python3 tools/randgen/randgen.py run --jobs 8 --strict
```

`gen` prints the run directory. It writes the generated JSON files to `gen/` within that directory and saves the profile snapshot, master seed, generator fingerprint, and SHA-256 hash of each case in `manifest.json`. The directory name follows the pattern `build/randgen/<profile>-m<hexadecimal-seed>/`. For example, the commands above create `build/randgen/default-m0000007b/`. Repeating the same profile and seed reuses the directory. Use different seeds to keep multiple batches.

By default, `validate`, `from-manifest`, `run`, and `report` select the most recently generated batch under `build/randgen/`. Use `--run-dir PATH` to select a different batch. After simulation, look in `logs/` for logs, `results.<engine>.tsv` for individual results, and `summary.<engine>.md` for the summary.

`gen` reads the [msync register count](cases.md#synchronization-registers) from `build/verilator/generated/msync_regs.txt` and samples native indices. Pass `--engine vcs` to use the VCS build. Without build metadata the default is 32. The manifest records the count for batch validation and replay. `validate --path` accepts all 32 logical indices by default. Pass `--engine verilator` or `--engine vcs` to check that a case fits that build without remapping. For offline generation or validation, set `--msync-regs 8`, `16`, or `32`.

`make clean` removes the default output under `build/`. To save generated files elsewhere, use `gen --out-root PATH`. For subsequent commands, specify the full run directory with `--run-dir`.

## Simulators

The Verilator runner is `build/verilator/cute_sequence_runner`. VCS uses `build/vcs/simv`. Build it before running cases:

```bash
make CUTE_PATH=/path/to/CUTE BACKEND=vcs build
python3 tools/randgen/randgen.py run --engine vcs --sample 8
```

`run` locates the simulator in the repository's build directory based on `--engine`, which accepts `verilator` (default) or `vcs`.

- `--sample N` applies only to VCS. It runs the first N cases in filename order.
- `--filter REGEX` selects cases by filename.
- `--timeout SECONDS` sets the wall-clock timeout per case. The defaults are 900 seconds for Verilator and 1800 seconds for VCS.
- `--jobs N` runs Verilator cases in parallel. VCS runs cases sequentially to limit license use.

To use `TestTopWithL2`, first build the selected backend with `TOP=TestTopWithL2`, then run the corresponding engine. The runner in the build directory determines the RTL top-level module. Randgen has no separate setting for it.

## Profiles and constraints

The built-in profiles are in `tools/randgen/profiles/`:

| Profile | Stimuli | Cases |
| --- | --- | ---: |
| `default` | 25 cases with one or two concurrent loads and 25 load–MMA chains, with at most one writeback per case | 50 |
| `hintq_stress` | 20 cases with three or four concurrent loads and 10 MMA chains to stress the load queue | 30 |
| `store_focus` | 20 cases in which every MMA chain writes back, plus 5 load stress cases | 25 |
| `shape_stress` | 20 MMA chains with M/K shapes known to cause problems | 20 |

If you omit `--master-seed`, the generator uses the profile's default seed. `--profile` also accepts a path to a custom JSON file. The `templates` field specifies the templates, counts, and parameters. The generator uses SplitMix64 and derives each case's seed from the master seed, template name, and index. The same profile, msync count, seed, and generator source produce identical JSON content. Use the filename and manifest to locate and reproduce a case.

These profiles sample shapes, registers, and data types from previously verified cases. The constraints reflect the CUTE configuration documented in `tools/randgen/constraints.py`. Passing `validate` does not guarantee that a different RTL configuration supports the same case. `validate` checks only the sequence subset supported by the generator. It performs neither RTL simulation nor numerical comparison with NEMU. `shape_stress` deliberately includes known problematic shapes outside the design constraints.

## Self-tests and result interpretation

Run the generator self-tests directly:

```bash
python3 tools/randgen/randgen.py selftest
```

With `BUILD_TESTING` enabled, CTest also registers the self-tests as `randgen_selftest`. They require Python 3.7 or later:

```bash
make BUILD_TESTING=ON build
ctest --test-dir build/verilator -R '^randgen_selftest$' --output-on-failure
```

For a VCS build, change the CTest directory to `build/vcs`.

By default, `run` classifies and records RTL assertions, command rejections, completion timeouts, and progress timeouts. Parse errors, scoreboard mismatches, simulator wall-clock timeouts, and unknown failures produce a nonzero exit status. `run --strict` requires every case to be `PASS`.

Both `run` and `report` accept `--baseline PATH.tsv` to compare results with a previous run. Outside strict mode, if a case's classification changes from the baseline for the same filename and there are no other failures, the command exits with status 3.

## Validate, reproduce, and archive cases

Use `validate --path PATH.json` to check a single file. By default, validation includes NEMU safety rules and design shape constraints. `--lenient` skips the NEMU safety rules. `--design-lenient` skips the design shape constraints. Use `--design-lenient` when validating an individual `shape_stress` case.

`report` rebuilds classifications and summaries from existing logs, for example with `python3 tools/randgen/randgen.py report --engine vcs`.

`from-manifest` regenerates each JSON file and verifies its SHA-256 hash. Changes to the generator or profile affect the fingerprint recorded in the manifest. With `--strict`, a fingerprint mismatch immediately returns exit status 2. Otherwise, the command warns and continues checking individual cases. After moving or updating the source, omit `--strict` to check whether an older manifest still produces identical JSON.

To archive a failing case, pass the full filename from `cases[].filename` in the manifest to `--case`:

```bash
python3 tools/randgen/randgen.py promote --case CASE_FILENAME --bucket ASSERT
```

Replace `CASE_FILENAME` with the filename to archive. `--bucket` is optional. The archive goes into `stimuli/repro/randgen/<date>-<case-name>/` and includes the JSON file, any available simulation log, the manifest, and a `report.md` file for your analysis. CTest does not register archives automatically. Rerun a case with `make case CASE=...`. For the full list of options, run `python3 tools/randgen/randgen.py --help` or pass `--help` to a subcommand.
