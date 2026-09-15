#!/usr/bin/env python3
"""Parameterized threshold sweep for the XSAICache PR#6 Matrix/HintQueue bug.

Derives load-only cases from repro/repro_matrix_hintqueue_v3.json by varying
the number of concurrent loader streams (1/2/3) and the C-stream size
(128/256/512/1024 cache lines per round).  Addresses stay fixed so every
round after the first is an all-L2-hit round; this keeps the traffic shape
(HintQueue enqueue burst vs 1-per-cycle retire) as the only free variable
and avoids the ChiSnCore DBID-pool limitation that fresh-address sweeps
would trip first.

Subcommands:
  gen              write case JSONs into repro/sweep/cases/
  run              run cases through one engine, archive logs, emit TSV
"""

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SWEEP_DIR = Path(__file__).resolve().parent

# C-stream shapes (rows, cols) with element_width 2 (i32); one row is
# cols*4 bytes, so lines per round = rows*cols*4/64.
C_SHAPES = {
    1024: (128, 128),
    512: (128, 64),
    256: (64, 64),
    128: (64, 32),
}

# Fixed A/B streams, straight from the v3 case.
A_SPEC = dict(target="a", matrix_slots=(0, 2), address="0x100000",
              stride=64, rows=128, columns=64, element_width=0, lines=128)
B_SPEC = dict(target="b", matrix_slots=(1, 3), address="0x200000",
              stride=128, rows=64, columns=128, element_width=0, lines=128)
C_BASE = dict(target="acc", matrix_slots=(4, 5), address="0x300000",
              element_width=2)

# (case id, has C?, has A?, has B?) -- s3_c1024 reproduces v3 exactly.
GRID = [
    ("s1_c1024", True, False, False),
    ("s1_c512", True, False, False),
    ("s1_c256", True, False, False),
    ("s1_c128", True, False, False),
    ("s2_c1024_a", True, True, False),
    ("s2_c512_a", True, True, False),
    ("s2_c256_a", True, True, False),
    ("s2_ab", False, True, True),
    ("s3_c1024", True, True, True),
    ("s3_c512", True, True, True),
    ("s3_c256", True, True, True),
    ("s3_c128", True, True, True),
]

ROUND_SETS = (8, 32)


def stream_ops(spec, round_index, c_lines=None):
    """One lsu op for a stream in one round; slot alternates per round so
    consecutive rounds of the same stream hit different TaskController slots
    (the v3 slot-rotation trick that keeps issue pressure continuous)."""
    if c_lines is not None:  # C stream: shape comes from the sweep axis
        rows, columns = C_SHAPES[c_lines]
        stride = columns * 4
    else:
        rows, columns = spec["rows"], spec["columns"]
        stride = spec["stride"]
    slot = spec["matrix_slots"][round_index % 2]
    return {
        "type": "lsu",
        "label": "load-{}-{}".format(spec["key"], round_index),
        "target": spec["target"],
        "matrix": slot,
        "address": spec["address"],
        "stride": stride,
        "rows": rows,
        "columns": columns,
        "element_width": spec["element_width"],
    }


def build_case(case_id, rounds, has_c, has_a, has_b):
    c_lines = (int(re.match(r"s\d+_c(\d+)", case_id).group(1))
               if has_c else None)
    specs = []
    if has_c:
        specs.append(dict(C_BASE, key="c", lines=c_lines))
    if has_a:
        specs.append(dict(A_SPEC, key="a"))
    if has_b:
        specs.append(dict(B_SPEC, key="b"))
    operations = []
    for round_index in range(rounds):
        for spec in specs:
            operations.append(
                stream_ops(spec, round_index, c_lines if spec["key"] == "c" else None))
    operations.append({
        "type": "release",
        "label": "completion-fence",
        "sync_read": 22,
    })
    case = {
        "version": 1,
        "name": "sweep-{}-r{}".format(case_id, rounds),
        "command_timeout": 8192,
        "drain_cycles": 0,
        "memory_response_latency": 8,
        "memory_response_source_delay": 1,
        "completion": {"release_mask": "0x400000", "timeout": 100000},
        "operations": operations,
    }
    return case, c_lines


def cmd_gen(args):
    cases_dir = SWEEP_DIR / "cases"
    cases_dir.mkdir(parents=True, exist_ok=True)
    for case_id, has_c, has_a, has_b in GRID:
        for rounds in ROUND_SETS:
            case, c_lines = build_case(case_id, rounds, has_c, has_a, has_b)
            path = cases_dir / "{}_r{}.json".format(case_id, rounds)
            path.write_text(json.dumps(case, indent=1) + "\n")
            print("wrote {} ({} ops)".format(path.relative_to(PROJECT_ROOT),
                                             len(case["operations"])))
    return 0


PASS_RE = re.compile(r"accepted (\d+) operations in (\d+) cycles")
VERILATOR_ASSERT_RE = re.compile(r"^\[(\d+)\] %Error: (\S+)", re.M)


def parse_verilator(text):
    match = PASS_RE.search(text)
    if match:
        return "PASS", int(match.group(2))
    match = VERILATOR_ASSERT_RE.search(text)
    if match:
        status = "HINTQ_ASSERT" if "CustomL1Hint" in match.group(2) \
            else "ASSERT:" + match.group(2)
        return status, int(match.group(1))
    return "ERROR", None


def parse_vcs(text):
    match = PASS_RE.search(text)
    if match:
        return "PASS", int(match.group(2))
    if "CustomL1Hint" in text and "Assertion failed" in text:
        # VCS stamps simulation time in ps; the L2 clock half-period is
        # 5000 ps (10 ns period, `always #5`).
        times = re.findall(r"time\s*[:=]\s*(\d+)\s*ps", text)
        if not times:
            times = re.findall(r"@\s*(\d+)\s*ps", text)
        if times:
            return "HINTQ_ASSERT", int(times[-1]) // 5000
        return "HINTQ_ASSERT", None
    return "ERROR", None


def cmd_run(args):
    cases_dir = SWEEP_DIR / "cases"
    logs_dir = SWEEP_DIR / "logs"
    logs_dir.mkdir(parents=True, exist_ok=True)
    pattern = re.compile(args.filter) if args.filter else None
    tag = "." + args.tag if args.tag else ""
    rows = []
    for path in sorted(cases_dir.glob("*.json")):
        if pattern and not pattern.search(path.name):
            continue
        name = path.stem
        sys.stdout.flush()
        if args.engine == "verilator":
            command = [str(PROJECT_ROOT / "build/cmake/cute_sequence_runner"),
                       "--case", str(path)]
        else:
            command = ["make", "-C", str(PROJECT_ROOT),
                       "CUTE_TEST_TOP=TestTopWithL2",
                       "CUTE_VCS_CASE={}".format(path), "vcs-case"]
        log_path = logs_dir / "{}.{}{}.log".format(name, args.engine, tag)
        try:
            proc = subprocess.run(command, capture_output=True, text=True,
                                  timeout=args.timeout)
            text = proc.stdout + proc.stderr
            status, cycles = (parse_verilator(text) if args.engine == "verilator"
                              else parse_vcs(text))
        except subprocess.TimeoutExpired as error:
            text = (error.stdout or "") + "\n[runner timeout]"
            status, cycles = "TIMEOUT", None
        log_path.write_text(
            "$ {}\n\n{}".format(" ".join(command), text))
        case = json.loads(path.read_text())
        streams = 0
        c_lines = 0
        per_round = 0
        for spec_key in ("a", "b"):
            if any(op.get("target") == spec_key for op in case["operations"]):
                streams += 1
                per_round += {"a": 128, "b": 128}[spec_key]
        for op in case["operations"]:
            if op.get("target") == "acc":
                streams += 1
                c_lines = op["rows"] * op["columns"] * 4 // 64
                per_round += c_lines
                break
        # operations = streams * rounds + 1 completion fence
        rounds = (len(case["operations"]) - 1) // streams if streams else 0
        total_responses = per_round * rounds
        throughput = ("{:.3f}".format(total_responses / cycles)
                      if cycles and status == "PASS" else "")
        rows.append((name, args.engine, streams, c_lines, rounds,
                     total_responses, status, cycles if cycles else "",
                     throughput))
        print("{:24s} {:9s} streams={} c={:4d} r={:2d} -> {:12s} {}".format(
            name, args.engine, streams, c_lines, rounds, status,
            cycles if cycles is not None else "-"))
    tsv_path = SWEEP_DIR / "results.{}{}.tsv".format(args.engine, tag)
    with tsv_path.open("w") as handle:
        handle.write("case\tengine\tstreams\tc_lines\trounds\t"
                     "total_responses\tstatus\tcycles\tresp_per_cycle\n")
        for row in rows:
            handle.write("\t".join(str(field) for field in row) + "\n")
    print("wrote {}".format(tsv_path.relative_to(PROJECT_ROOT)))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    sub.add_parser("gen", help="generate sweep case JSONs").set_defaults(
        func=cmd_gen)

    run_parser = sub.add_parser("run", help="run cases on one engine")
    run_parser.add_argument("--engine", choices=("verilator", "vcs"),
                            default="verilator")
    run_parser.add_argument("--filter", default=None,
                            help="regex on case file name")
    run_parser.add_argument("--timeout", type=int, default=900,
                            help="per-case wall-clock seconds")
    run_parser.add_argument("--tag", default=None,
                            help="suffix for log/TSV names (e.g. 'fixed', "
                                 "'prefix') so legs do not overwrite")
    run_parser.set_defaults(func=cmd_run)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
