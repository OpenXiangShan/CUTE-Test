# cute-test contributor guide

## Scope

- This repository is a verification harness for an external CUTE checkout.
- Do not modify CUTE RTL, Chisel, `TestTop`, or CUTE configuration unless the
  task explicitly authorizes it. Generated files under `build/` are disposable.

## Tests and builds

- Local build/test: `make CUTE_PATH=/path/to/CUTE test`.
- Regenerate RTL only when required: `make CUTE_PATH=/path/to/CUTE rtl`.
- Remote VCS regression: `make vcs-test`; coverage: `make vcs-coverage`.
- Prefer the narrowest relevant test first; run the full affected regression
  after changing the runner, JSON schema, or coverage flow.

## JSON cases

- Put backend-neutral operation sequences in `cases/`; they run locally and in
  VCS.
- Put VCS-only external-interface scenarios in `vcs/cases/` only when they use
  `transport`, `events`, or `coverage_goals`. Do not duplicate a case.
- Keep new JSON fields optional and default-compatible with existing cases;
  add strict parser coverage for new schema.

## VCS coverage

- Coverage is intentionally limitedt to `CUTEV2Top` and `Cute2TL` subtrees by
  `vcs/cute_coverage.hier`. Do not include `TestTop`, RocketChip TileLink IP,
  the VCS testbench, or other integraion/library modules in CUTE metrics.
- Keep the same hierarchy file on both VCS (`-cm_hier`) and URG (`-hier`).
- Update `README.md` and `VCS_COVERAGE_ANALYSIS.md` when coverage scope,
  reporting, or test classification changes.
