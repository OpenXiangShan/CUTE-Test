# cute-test contributor guide

## Scope

- This repository is a verification harness for an external CUTE checkout.
- Do not modify CUTE RTL, Chisel, `TestTop`, or CUTE configuration unless the task explicitly authorizes it. Generated files under `build/` are disposable.

## Tests and builds

- Follow the build and test instructions in `README.md`, including its prerequisites, environment setup, and `make` targets.
- If the user explicitly specifies how to run VCS backend commands, follow their instructions. Otherwise, run them over SSH on `$(USER)@172.28.10.101` after loading the environment on the remote host with `module load synopsys/vcs/Q-2020.03-SP2 && module load license`.
- Prefer the narrowest relevant test first; run the full affected regression after changing the runner, JSON schema, or coverage flow.

## JSON cases

- Put VCS-only external-interface scenarios in `stimuli/cases/vcs` only when they use `transport`, `events`, or `coverage_goals`. Do not duplicate a case.
- Keep new JSON fields optional and default-compatible with existing cases; add strict parser coverage for new schema.
- When a case fails, investigate the cause. If it is clear, summarize the relevant findings concisely and add them to `docs/reports/`.

## Coverage

- Coverage is intentionally limited to the `CUTEV2Top` and `Cute2TL` subtrees by `src/vcs/cute_coverage.hier`. Do not include `TestTop`, RocketChip TileLink IP, the VCS testbench, or other integration/library modules in CUTE metrics.
- After each coverage run, analyze the results, summarize the coverage report concisely, and add the summary to `docs/analysis/`.
