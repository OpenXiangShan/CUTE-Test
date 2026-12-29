#!/usr/bin/env python3
"""CUTE-Test constrained random stimulus generator.

Subcommands:
  gen          render a profile's cases into build/randgen/<run>/gen/
  run          execute a generated run (Verilator parallel / VCS sample)
  report       re-bucket an existing run from its logs
  validate     run the local legality mirror over generated cases
  from-manifest  regenerate + verify a run byte-for-byte
  promote      copy a failing case into stimuli/repro/randgen/
  selftest     run test_randgen.py

Everything is derived from (profile, msync count, master seed, generator source),
so a filename and the manifest identify a case. Generated cases stay out of
the automatically registered RTL suites in stimuli/cases/.
"""

import argparse
import datetime
import glob
import hashlib
import json
import os
import re
import shlex
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import constraints
import report as report_mod
import runner as runner_mod
from rng import Rng, derive_seed
from templates import TEMPLATES

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
DEFAULT_OUT_ROOT = os.path.join(ROOT, "build", "randgen")


def generator_fingerprint():
    """sha256 over the generator sources + profiles: the reproducibility
    contract (same fingerprint => same cases from same seed)."""
    digest = hashlib.sha256()
    for path in sorted(glob.glob(os.path.join(HERE, "*.py"))
                       + glob.glob(os.path.join(HERE, "templates", "*.py"))
                       + glob.glob(os.path.join(HERE, "profiles", "*.json"))):
        digest.update(os.path.relpath(path, HERE).encode("utf-8"))
        with open(path, "rb") as handle:
            digest.update(handle.read())
    return digest.hexdigest()


def render_case(template_name, params, index, master_seed):
    template = TEMPLATES.get(template_name)
    if template is None:
        raise SystemExit("unknown template {!r}".format(template_name))
    seed = derive_seed(master_seed, template_name, index)
    generated = template(Rng(seed), params)
    filename = "{}_{:04d}_{:08x}.json".format(template_name, index, seed)
    generated.filename = filename
    return generated


def load_profile(profile):
    if os.path.isfile(profile):
        path = profile
    else:
        path = os.path.join(HERE, "profiles", profile + ".json")
        if not os.path.isfile(path):
            raise SystemExit("profile not found: {}".format(profile))
    with open(path) as handle:
        data = json.load(handle)
    data["_path"] = path
    return data


def run_dir_for(out_root, profile_name, master_seed):
    return os.path.join(out_root,
                        "{}-m{:08x}".format(profile_name, master_seed))


def target_msync_regs(args):
    if args.msync_regs is not None:
        return args.msync_regs
    path = os.path.join(ROOT, "build", args.engine, "generated", "msync_regs.txt")
    if not os.path.isfile(path):
        return 32  # Offline generation before the first simulator build.
    with open(path) as handle:
        count = int(handle.read())
    if count not in constraints.MSYNC_COUNTS:
        raise SystemExit("unsupported msync count {} in {}".format(count, path))
    return count


def cmd_gen(args):
    profile = load_profile(args.profile)
    msync_regs = target_msync_regs(args)
    profile_name = re.sub(r"\.json$", "", os.path.basename(profile["_path"]))
    master_seed = args.master_seed if args.master_seed is not None \
        else int(profile.get("master_seed", 1))
    out_root = os.path.abspath(args.out_root or DEFAULT_OUT_ROOT)
    run_dir = run_dir_for(out_root, profile_name, master_seed)
    gen_dir = os.path.join(run_dir, "gen")
    os.makedirs(gen_dir, exist_ok=True)

    manifest = {
        "profile_name": profile_name,
        "profile": {key: value for key, value in profile.items()
                    if not key.startswith("_")},
        "master_seed": master_seed,
        "msync_regs": msync_regs,
        "fingerprint": generator_fingerprint(),
        "created": datetime.datetime.now().isoformat(timespec="seconds"),
        "cases": [],
    }
    for spec in profile["templates"]:
        name = spec["name"]
        count = int(spec["count"])
        # Record the width with each template for build-independent replay.
        params = dict(spec.get("params", {}), msync_regs=msync_regs)
        for index in range(count):
            generated = render_case(name, params, index, master_seed)
            errors = constraints.validate(json.loads(generated.text),
                                          msync_regs=msync_regs,
                                          nemu_strict=True,
                                          design_strict=not params.get(
                                              "shape_stress"))
            if errors:
                raise SystemExit("generator produced an illegal case "
                                 "{}: {}".format(generated.filename, errors))
            path = os.path.join(gen_dir, generated.filename)
            with open(path, "w") as handle:
                handle.write(generated.text)
            manifest["cases"].append({
                "filename": generated.filename,
                "sha256": hashlib.sha256(
                    generated.text.encode("utf-8")).hexdigest(),
                "template": name,
                "params": params,
                "meta": generated.meta,
            })
    with open(os.path.join(run_dir, "manifest.json"), "w") as handle:
        json.dump(manifest, handle, indent=1, sort_keys=False)
        handle.write("\n")
    print("gen: {} cases ({} msync registers) -> {}".format(
        len(manifest["cases"]), msync_regs, gen_dir))
    print("run dir: {}".format(run_dir))
    return 0


def find_run_dir(args_run_dir):
    if args_run_dir:
        return os.path.abspath(args_run_dir)
    candidates = sorted(glob.glob(os.path.join(DEFAULT_OUT_ROOT, "*")),
                        key=os.path.getmtime)
    for candidate in reversed(candidates):
        if os.path.isfile(os.path.join(candidate, "manifest.json")):
            return candidate
    raise SystemExit("no run dir found under {} "
                     "(pass --run-dir)".format(DEFAULT_OUT_ROOT))


def load_manifest(run_dir):
    with open(os.path.join(run_dir, "manifest.json")) as handle:
        return json.load(handle)


def merge_meta(manifest):
    by_file = {entry["filename"]: entry for entry in manifest["cases"]}
    return by_file


def cmd_run(args):
    run_dir = find_run_dir(args.run_dir)
    manifest = load_manifest(run_dir)
    by_file = merge_meta(manifest)
    gen_dir = os.path.join(run_dir, "gen")
    case_paths = sorted(os.path.join(gen_dir, name) for name in by_file)
    if args.filter:
        pattern = re.compile(args.filter)
        case_paths = [path for path in case_paths
                      if pattern.search(os.path.basename(path))]
    if args.engine == "vcs" and args.sample:
        case_paths = case_paths[:args.sample]
    if not case_paths:
        raise SystemExit("no generated cases match the run selection")

    executable = runner_mod.simulator_executable(ROOT, args.engine)
    if not os.path.isfile(executable) or not os.access(executable, os.X_OK):
        raise SystemExit("Simulator not found or not executable: {} "
                         "(run make BACKEND={} build)"
                         .format(executable, args.engine))

    print("run: {} cases, engine {}, run dir {}".format(
        len(case_paths), args.engine, run_dir))
    results = runner_mod.run_batch(
        case_paths, args.engine, ROOT,
        os.path.join(run_dir, "logs"),
        jobs=args.jobs, timeout=args.timeout)
    for row in results:
        entry = by_file.get(row["case"], {})
        row.update(entry.get("meta", {}))
        row["template"] = entry.get("template", "?")
    results_path = os.path.join(run_dir, "results.{}.tsv".format(args.engine))
    summary_path = os.path.join(run_dir, "summary.{}.md".format(args.engine))
    report_mod.write_results(results_path, results)
    report_mod.write_summary(summary_path, results)
    for row in results:
        print("{:55s} {:20s} {}".format(
            row["case"], row["bucket"], row.get("cycles", "")))
    code = report_mod.exit_code(results, strict=args.strict,
                                baseline=args.baseline)
    print("exit code {} -> {}".format(code, results_path))
    return code


def cmd_report(args):
    run_dir = find_run_dir(args.run_dir)
    manifest = load_manifest(run_dir)
    by_file = merge_meta(manifest)
    log_dir = os.path.join(run_dir, "logs")
    suffix = args.engine or "verilator"
    results = []
    for entry in manifest["cases"]:
        log_path = os.path.join(
            log_dir, "{}.{}.log".format(entry["filename"], suffix))
        if not os.path.isfile(log_path):
            continue
        with open(log_path) as handle:
            text = handle.read()
        exit_code = None
        bucket, cycles = report_mod.classify(
            text, None, 1 if "[runner] wall timeout" in text else None)
        row = {"case": entry["filename"], "bucket": bucket,
               "cycles": cycles, "exit": exit_code, "wall_s": None}
        row.update(entry.get("meta", {}))
        row["template"] = entry.get("template", "?")
        results.append(row)
    if args.engine:
        suffix = args.engine
    else:
        suffix = "verilator"
    report_mod.write_results(os.path.join(
        run_dir, "results.{}.tsv".format(suffix)), results)
    report_mod.write_summary(os.path.join(
        run_dir, "summary.{}.md".format(suffix)), results)
    for row in results:
        print("{:55s} {}".format(row["case"], row["bucket"]))
    return report_mod.exit_code(results, strict=args.strict,
                                baseline=args.baseline)


def cmd_validate(args):
    targets = []
    if args.path:
        targets = [args.path]
    else:
        run_dir = find_run_dir(args.run_dir)
        targets = sorted(glob.glob(os.path.join(run_dir, "gen", "*.json")))
    # Existing cases can address all logical v1 registers. An explicit target
    # additionally checks that a case needs no remapping on that build.
    if args.engine or args.msync_regs:
        msync_regs = target_msync_regs(args)
    else:
        msync_regs = 32 if args.path else load_manifest(run_dir).get("msync_regs", 32)
    failures = 0
    for path in targets:
        with open(path) as handle:
            case = json.load(handle)
        errors = constraints.validate(case, nemu_strict=not args.lenient,
                                      msync_regs=msync_regs,
                                      design_strict=not args.design_lenient)
        if errors:
            failures += 1
            print("{}:".format(path))
            for error in errors:
                print("  - {}".format(error))
    print("validate: {} cases, {} illegal".format(len(targets), failures))
    return 1 if failures else 0


def cmd_from_manifest(args):
    run_dir = find_run_dir(args.run_dir)
    manifest = load_manifest(run_dir)
    current = generator_fingerprint()
    if current != manifest["fingerprint"]:
        print("WARNING: generator fingerprint changed\n"
              "  manifest: {}\n  current:  {}\n"
              "  regenerated cases may differ from the archived run".format(
                  manifest["fingerprint"], current))
        if args.strict:
            return 2
    master_seed = manifest["master_seed"]
    mismatches = 0
    for entry in manifest["cases"]:
        match = re.search(r"_(\d{4})_", entry["filename"])
        if not match:
            mismatches += 1
            print("BADNAME: {}".format(entry["filename"]))
            continue
        index = int(match.group(1))
        generated = render_case(entry["template"], entry["params"],
                                index, master_seed)
        digest = hashlib.sha256(
            generated.text.encode("utf-8")).hexdigest()
        if digest != entry["sha256"]:
            mismatches += 1
            print("MISMATCH: {}".format(entry["filename"]))
    print("from-manifest: {} cases, {} mismatches".format(
        len(manifest["cases"]), mismatches))
    return 1 if mismatches else 0


def cmd_promote(args):
    run_dir = find_run_dir(args.run_dir)
    manifest = load_manifest(run_dir)
    by_file = merge_meta(manifest)
    if args.case not in by_file:
        raise SystemExit("case not in manifest: {}".format(args.case))
    entry = by_file[args.case]
    stamp = datetime.date.today().strftime("%Y%m%d")
    slug = re.sub(r"\.json$", "", args.case)
    dest_dir = os.path.join(ROOT, "stimuli", "repro", "randgen",
                            "{}-{}".format(stamp, slug))
    os.makedirs(dest_dir, exist_ok=True)
    shutil.copy(os.path.join(run_dir, "gen", args.case), dest_dir)
    log_dir = os.path.join(run_dir, "logs")
    log_suffix = ""
    for suffix in (".verilator.log", ".vcs.log", ".log"):
        candidate = args.case + suffix
        log_path = os.path.join(log_dir, candidate)
        if os.path.isfile(log_path):
            shutil.copy(log_path, dest_dir)
            log_suffix = suffix
            break
    snapshot = {
        "profile_name": manifest["profile_name"],
        "master_seed": manifest["master_seed"],
        "fingerprint": manifest["fingerprint"],
        "template": entry["template"],
        "params": entry["params"],
        "meta": entry["meta"],
    }
    with open(os.path.join(dest_dir, "manifest.json"), "w") as handle:
        json.dump(snapshot, handle, indent=1)
        handle.write("\n")
    with open(os.path.join(dest_dir, "report.md"), "w") as handle:
        handle.write("# {}\n\n".format(slug))
        handle.write("- bucket: {}\n".format(args.bucket or "(fill in)"))
        handle.write("- template: {} (master_seed {}, params {})\n".format(
            entry["template"], manifest["master_seed"], entry["params"]))
        handle.write("- meta: {}\n".format(json.dumps(entry["meta"])))
        case_path = os.path.relpath(os.path.join(dest_dir, args.case), ROOT)
        if log_suffix == ".vcs.log":
            simulator = runner_mod.simulator_executable(ROOT, "vcs")
            sim_path = os.path.relpath(simulator, ROOT)
            run_path = os.path.join("build", "vcs", "repro", os.path.basename(dest_dir))
            handle.write('- reproduce (VCS): `cmake {} {} -DRUN_DIR="$PWD"/{} '
                         '-P cmake/run_vcs_case.cmake`\n'.format(
                             shlex.quote("-DSIMULATOR=" + sim_path),
                             shlex.quote("-DCASE_FILE=" + case_path),
                             shlex.quote(run_path)))
        else:
            simulator = runner_mod.simulator_executable(ROOT, "verilator")
            handle.write("- reproduce: `{} --case {}`\n".format(
                os.path.relpath(simulator, ROOT), case_path))
        handle.write("- analysis: (fill in)\n")
    print("promoted {} -> {}".format(args.case, dest_dir))
    return 0


def cmd_selftest(args):
    import unittest
    test_dir = os.path.join(ROOT, "tests", "randgen")
    suite = unittest.defaultTestLoader.discover(test_dir, pattern="test_*.py")
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    gen = sub.add_parser("gen", help="render a profile's cases")
    gen.add_argument("--profile", default="default")
    gen.add_argument("--master-seed", type=int, default=None)
    gen.add_argument("--out-root", default=None)
    gen.set_defaults(func=cmd_gen)

    run = sub.add_parser("run", help="execute a generated run")
    run.add_argument("--run-dir", default=None)
    run.add_argument("--engine", choices=("verilator", "vcs"),
                     default="verilator")
    run.add_argument("--jobs", type=int, default=32)
    run.add_argument("--timeout", type=int, default=None)
    run.add_argument("--sample", type=int, default=0,
                     help="only first N cases (VCS spot checks)")
    run.add_argument("--filter", default=None,
                     help="regex on case filename")
    run.add_argument("--strict", action="store_true",
                     help="any non-PASS exits 1")
    run.add_argument("--baseline", default=None,
                     help="previous results.tsv; bucket change exits 3")
    run.set_defaults(func=cmd_run)

    rep = sub.add_parser("report", help="re-bucket a run from its logs")
    rep.add_argument("--run-dir", default=None)
    rep.add_argument("--engine", default=None)
    rep.add_argument("--strict", action="store_true")
    rep.add_argument("--baseline", default=None)
    rep.set_defaults(func=cmd_report)

    val = sub.add_parser("validate", help="legality-mirror check")
    for command in (gen, val):
        command.add_argument("--engine", choices=("verilator", "vcs"),
                             default="verilator" if command is gen else None,
                             help="generate or check native msync indices for this build")
        command.add_argument("--msync-regs", type=int, choices=constraints.MSYNC_COUNTS,
                             help="override the build or manifest msync count")
    val.add_argument("--path", default=None)
    val.add_argument("--run-dir", default=None)
    val.add_argument("--lenient", action="store_true",
                     help="skip NEMU-strict rules")
    val.add_argument("--design-lenient", action="store_true",
                     help="skip mma design-shape rules (for known-bug "
                          "shapes, e.g. shape_stress corpus cases)")
    val.set_defaults(func=cmd_validate)

    fm = sub.add_parser("from-manifest", help="regenerate + verify")
    fm.add_argument("--run-dir", default=None)
    fm.add_argument("--strict", action="store_true",
                    help="fingerprint mismatch exits 2")
    fm.set_defaults(func=cmd_from_manifest)

    pro = sub.add_parser("promote", help="archive a failing case")
    pro.add_argument("--run-dir", default=None)
    pro.add_argument("--case", required=True)
    pro.add_argument("--bucket", default=None)
    pro.set_defaults(func=cmd_promote)

    st = sub.add_parser("selftest", help="run test_randgen.py")
    st.set_defaults(func=cmd_selftest)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
