"""Batch execution: Verilator in parallel, VCS serial to limit license use."""

import os
import subprocess

from multiprocessing import Pool

import report as report_mod

DEFAULT_VERILATOR_TIMEOUT = 900
DEFAULT_VCS_TIMEOUT = 1800


def simulator_executable(root, engine):
    if engine == "verilator":
        return os.path.join(root, "build/verilator/cute_sequence_runner")
    return os.path.join(root, "build/vcs/simv")


def _run_one(job):
    case_path, engine, root, timeout, log_dir = job
    name = os.path.basename(case_path)
    log_path = os.path.join(log_dir, "{}.{}.log".format(name, engine))
    simulator = simulator_executable(root, engine)
    if engine == "verilator":
        command = [simulator, "--case", case_path]
    else:
        run_dir = os.path.join(log_dir, "vcs-runs", name)
        command = ["cmake", "-DSIMULATOR=" + simulator, "-DCASE_FILE=" + case_path,
                   "-DRUN_DIR=" + run_dir, "-P", os.path.join(root, "cmake/run_vcs_case.cmake")]
    try:
        done = subprocess.run(command, cwd=log_dir, capture_output=True, text=True,
                              timeout=timeout)
        text = done.stdout + done.stderr
        exit_code = done.returncode
        wall_s = None
    except subprocess.TimeoutExpired as expired:
        text = ((expired.stdout or b"").decode("utf-8", "replace")
                if isinstance(expired.stdout, bytes) else (expired.stdout
                                                           or ""))
        text += "\n[runner] wall timeout after {}s".format(timeout)
        exit_code = None
        wall_s = timeout
    with open(log_path, "w") as handle:
        handle.write(text)
    bucket, cycles = report_mod.classify(text, exit_code, wall_s)
    return {"case": name, "bucket": bucket, "cycles": cycles,
            "exit": exit_code, "wall_s": wall_s}


def run_batch(case_paths, engine, root, log_dir, jobs=32,
              timeout=None):
    """Returns result rows in the same order as case_paths."""
    if not case_paths:
        return []
    case_paths = [os.path.abspath(path) for path in case_paths]
    root = os.path.abspath(root)
    log_dir = os.path.abspath(log_dir)
    os.makedirs(log_dir, exist_ok=True)
    if timeout is None:
        timeout = (DEFAULT_VERILATOR_TIMEOUT if engine == "verilator"
                   else DEFAULT_VCS_TIMEOUT)
    jobs_list = [(path, engine, root, timeout, log_dir)
                 for path in case_paths]
    if engine == "vcs" or jobs <= 1:
        results = [_run_one(job) for job in jobs_list]
    else:
        with Pool(min(jobs, len(jobs_list))) as pool:
            results = pool.map(_run_one, jobs_list)
    return results
