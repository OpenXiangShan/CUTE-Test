"""Bucket classification and run reporting.

Bucket strings are identical across engines: both DPI layers print the
same failure sentences (verified against cute_vcs_dpi_l2.cpp:269-288 and
src/sequence_main.cpp).  Regexes are ported from repro/sweep/sweep.py.
"""

import collections
import re

PASS = "PASS"
PARSE_ERROR = "PARSE_ERROR"
CMD_NOT_ACCEPTED = "CMD_NOT_ACCEPTED"
COMPLETION_TIMEOUT = "COMPLETION_TIMEOUT"
WATCHDOG = "WATCHDOG"
DBID_EXHAUSTED = "DBID_EXHAUSTED"
TXNID_REUSE = "TXNID_REUSE"
ASSERT = "ASSERT"
HINTQ_ASSERT = "HINTQ_ASSERT"
SCOREBOARD_MISMATCH = "SCOREBOARD_MISMATCH"
WALL_TIMEOUT = "WALL_TIMEOUT"
UNKNOWN_FAIL = "UNKNOWN_FAIL"

# Buckets that reflect known RTL/landscape behavior, not generator faults.
KNOWN_BUCKETS = {PASS, CMD_NOT_ACCEPTED, COMPLETION_TIMEOUT, WATCHDOG,
                 DBID_EXHAUSTED, TXNID_REUSE, ASSERT, HINTQ_ASSERT}
# Buckets that mean the generator or infrastructure is broken.
FAULT_BUCKETS = {PARSE_ERROR, SCOREBOARD_MISMATCH, WALL_TIMEOUT, UNKNOWN_FAIL}

_PASS_RE = re.compile(r": accepted (\d+) operations in (\d+) cycles")
# "watchdog: no progress for 16384 cycles (last progress at cycle 11, ...".
_WATCHDOG_RE = re.compile(
    r"watchdog: no progress for (\d+) cycles "
    r"\(last progress at cycle (\d+)")
_ASSERT_RE = re.compile(r"^\[(\d+)\] %Error: (\S+)", re.MULTILINE)
_VCS_ASSERT_RE = re.compile(r"Assertion failed")
_VCS_TIME_RE = re.compile(r"time:\s*(\d+)\s*ps")


def classify(text, exit_code, wall_s=None):
    """-> (bucket, cycles_or_None).  PASS checked first, then most-specific
    failure sentences, assert before generic exit-code fallbacks."""
    match = _PASS_RE.search(text)
    if match:
        return PASS, int(match.group(2))
    if "was not accepted within" in text:
        return CMD_NOT_ACCEPTED, None
    if "completion condition for release mask" in text:
        return COMPLETION_TIMEOUT, None
    match = _WATCHDOG_RE.search(text)
    if match:
        # Trip cycle = last progress + the quiet window that tripped.
        return WATCHDOG, int(match.group(1)) + int(match.group(2))
    if "DBID pool exhausted" in text:
        return DBID_EXHAUSTED, None
    if "txnID" in text and "reused while write still outstanding" in text:
        return TXNID_REUSE, None
    if "scoreboard failed" in text or "result check failed" in text:
        return SCOREBOARD_MISMATCH, None
    match = _ASSERT_RE.search(text)
    if match:
        cycles = int(match.group(1))
        bucket = HINTQ_ASSERT if "CustomL1Hint" in match.group(2) else ASSERT
        return bucket, cycles
    if _VCS_ASSERT_RE.search(text):
        times = _VCS_TIME_RE.findall(text)
        cycles = int(times[-1]) // 5000 if times else None
        bucket = HINTQ_ASSERT if "CustomL1Hint" in text else ASSERT
        return bucket, cycles
    if wall_s is not None and exit_code is None:
        return WALL_TIMEOUT, None
    # exit 2 is a parse error for the Verilator runner binary; via GNU make
    # (VCS path) exit 2 means any target failure, so only trust it when no
    # failure signature above matched.
    if exit_code == 2:
        return PARSE_ERROR, None
    return UNKNOWN_FAIL, None


def write_results(path, results):
    """results: list of dicts (case, bucket, cycles, exit, wall_s, plus
    whatever meta columns the caller merged in)."""
    meta_keys = []
    for row in results:
        for key in row:
            if key not in ("case", "bucket", "cycles", "exit", "wall_s") \
                    and key not in meta_keys:
                meta_keys.append(key)
    with open(path, "w") as handle:
        handle.write("\t".join(["case", "bucket", "cycles", "exit", "wall_s"]
                               + meta_keys) + "\n")
        for row in results:
            handle.write("\t".join(str(row.get(key, "")) for key in
                                   ["case", "bucket", "cycles", "exit",
                                    "wall_s"] + meta_keys) + "\n")


def write_summary(path, results, notes=()):
    counts = collections.OrderedDict(
        (bucket, 0) for bucket in
        [PASS, CMD_NOT_ACCEPTED, COMPLETION_TIMEOUT, WATCHDOG,
         DBID_EXHAUSTED, TXNID_REUSE, ASSERT, HINTQ_ASSERT,
         SCOREBOARD_MISMATCH, PARSE_ERROR, WALL_TIMEOUT, UNKNOWN_FAIL])
    by_template = collections.defaultdict(collections.Counter)
    for row in results:
        counts[row["bucket"]] += 1
        by_template[row.get("template", "?")][row["bucket"]] += 1
    lines = ["# randgen run summary", ""]
    lines.append("| bucket | count |")
    lines.append("|---|---|")
    for bucket, count in counts.items():
        if count:
            lines.append("| {} | {} |".format(bucket, count))
    for template in sorted(by_template):
        lines.append("")
        lines.append("## {} ({} cases)".format(
            template, sum(by_template[template].values())))
        lines.append(", ".join("{}={}".format(bucket, count) for bucket,
                               count in sorted(
                                   by_template[template].items())))
    stratified = collections.defaultdict(list)
    for row in results:
        if row["bucket"] != PASS:
            key = "store" if row.get("has_store") else "no_store"
            if row.get("known_bug_shapes"):
                key = "known_bug_shapes"
            stratified[key].append(row["case"])
    for key in sorted(stratified):
        lines.append("")
        lines.append("### non-PASS, {}".format(key))
        lines.extend("- {}".format(name) for name in stratified[key])
    for note in notes:
        lines.append("")
        lines.append(note)
    with open(path, "w") as handle:
        handle.write("\n".join(lines) + "\n")


def exit_code(results, strict=False, baseline=None):
    """0 = known landscape (or all PASS); 1 = generator/infra fault;
    3 = regression vs baseline results.tsv (same case, different bucket)."""
    if strict:
        return 0 if all(r["bucket"] == PASS for r in results) else 1
    for row in results:
        if row["bucket"] in FAULT_BUCKETS:
            return 1
    if baseline is not None:
        base = {}
        with open(baseline) as handle:
            next(handle)
            for line in handle:
                fields = line.rstrip("\n").split("\t")
                if len(fields) >= 2:
                    base[fields[0]] = fields[1]
        for row in results:
            if row["case"] in base and base[row["case"]] != row["bucket"]:
                return 3
    return 0
