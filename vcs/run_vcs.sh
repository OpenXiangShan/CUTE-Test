#!/usr/bin/env bash
set -euo pipefail

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
rtl_dir="$project_root/build/rtl"
mode=${1:-coverage}
case_path=${2:-}

vcs_cpp=${CUTE_VCS_CPP:-/usr/bin/g++}
vcs_jobs=${CUTE_VCS_JOBS:-16}
vcs_run_jobs=${CUTE_VCS_RUN_JOBS:-8}
nemu_golden_library=${CUTE_NEMU_GOLDEN_LIBRARY:-}
vcs_cflags="-std=c++11 -I$project_root/include -I$project_root/third_party"
coverage_hier="$project_root/vcs/cute_coverage.hier"
fsm_exclusions="$project_root/vcs/fsm_exclusions.el"
fsm_rtl_checksums="$project_root/vcs/fsm_exclusions.sha256"
fsm_rtl_check="$project_root/vcs/check_fsm_exclusion_rtl.sh"
fsm_report_check="$project_root/vcs/check_fsm_coverage_report.sh"

require_rtl() {
  if [[ ! -f "$rtl_dir/TestTop.sv" || ! -f "$rtl_dir/filelist.f" ]]; then
    echo "error: generated RTL is missing at $rtl_dir; run make CUTE_PATH=/path/to/CUTE rtl first" >&2
    exit 2
  fi
}

compile_simv() {
  local build_dir=$1
  local coverage=$2
  local compile_rtl_dir=${3:-$rtl_dir}

  mkdir -p "$build_dir"
  # VCS does not track C++ header dependencies in its -Mdir cache. Rebuild the
  # derived C++ objects so header changes cannot leave stale objects at link time.
  cmake -E remove_directory "$build_dir/csrc"
  local -a command=(
    vcs -full64 -cpp "$vcs_cpp" -CFLAGS "$vcs_cflags"
    -sverilog -timescale=1ns/1ps +define+PRINTF_COND=0 -j "$vcs_jobs"
  )
  if [[ "$coverage" == on ]]; then
    if [[ ! -f "$coverage_hier" ]]; then
      echo "error: coverage hierarchy file is missing: $coverage_hier" >&2
      exit 2
    fi
    command+=(-cm line+cond+fsm+tgl -cm_hier "$coverage_hier"
              -cm_dir "$build_dir/template.vdb")
  fi
  command+=(-f filelist.f array_ext.v array_0_ext.v
            "$project_root/vcs/vcs_tb.sv" "$project_root/vcs/cute_vcs_dpi.cpp"
            "$project_root/src/sequence_format.cpp" "$project_root/src/scoreboard.cpp"
            "$project_root/src/nemu_golden_model.cpp"
            "$project_root/src/nemu_golden_reference.cpp"
            "$project_root/src/tilelink_memory.cpp"
            -top cute_vcs_tb -Mdir="$build_dir/csrc" -o "$build_dir/simv"
            -LDFLAGS "-ldl"
            -l "$build_dir/compile.log")

  (
    cd "$compile_rtl_dir"
    "${command[@]}"
  )
}

run_one() {
  local simv=$1
  local coverage_template=$2
  local case_file=$3
  local case_name
  case_name=$(basename "${case_file%.json}")
  local log_dir=${CUTE_VCS_LOG_DIR:?CUTE_VCS_LOG_DIR must be set by the selected mode}
  local log_file="$log_dir/$case_name.log"
  local simv_dir
  simv_dir=$(dirname "$simv")
  local run_dir="$simv_dir/runs/$case_name"
  local coverage_dir=""
  local -a run_args=("+CUTE_CASE=$case_file")

  if [[ -n "$nemu_golden_library" ]]; then
    run_args+=("+CUTE_NEMU_GOLDEN=$nemu_golden_library")
  fi

  if ! mkdir -p "$log_dir" ||
      ! cmake -E remove_directory "$run_dir" ||
      ! cmake -E make_directory "$run_dir"; then
    echo "error: could not prepare VCS run directory for $case_name" >&2
    return 1
  fi

  if [[ -n "$coverage_template" ]]; then
    coverage_dir="$simv_dir/vdb/$case_name.vdb"
    if ! cmake -E copy_directory "$coverage_template" "$coverage_dir"; then
      echo "error: could not create coverage VDB for $case_name" >&2
      return 1
    fi
    if ! (
      cd "$run_dir"
      "$simv" -cm line+cond+fsm+tgl -cm_dir "$coverage_dir" \
        -cm_name "$case_name" "${run_args[@]}"
    ) >"$log_file" 2>&1; then
      echo "error: VCS exited unsuccessfully for $case_name; see $log_file" >&2
      tail -n 80 "$log_file" >&2
      return 1
    fi
  else
    if ! (
      cd "$run_dir"
      "$simv" "${run_args[@]}"
    ) >"$log_file" 2>&1; then
      echo "error: VCS exited unsuccessfully for $case_name; see $log_file" >&2
      tail -n 80 "$log_file" >&2
      return 1
    fi
  fi

  # This VCS version reports $fatal with a zero process exit status, so the
  # simulator log is the authoritative result for a DPI-driven test point.
  if grep -q 'Fatal:' "$log_file"; then
    echo "error: VCS test point failed: $case_name; see $log_file" >&2
    tail -n 80 "$log_file" >&2
    return 1
  fi
  if ! grep -m 1 ': accepted ' "$log_file"; then
    echo "error: VCS test point produced no completion result: $case_name; see $log_file" >&2
    tail -n 80 "$log_file" >&2
    return 1
  fi
}

run_all() {
  local simv=$1
  local coverage_template=$2
  local case_file
  local -a cases=()
  local -a worker_pids=()
  local case_count
  local worker_count
  local worker
  local status=0
  shift 2
  local -a case_dirs=("$@")

  while IFS= read -r -d '' case_file; do
    cases+=("$case_file")
  done < <(find "${case_dirs[@]}" \
      -maxdepth 1 -type f -name '*.json' -print0 | sort -z)

  case_count=${#cases[@]}
  if [[ "$case_count" -eq 0 ]]; then
    echo "error: no JSON sequence cases found" >&2
    exit 2
  fi
  if ! [[ "$vcs_run_jobs" =~ ^[1-9][0-9]*$ ]]; then
    echo "error: CUTE_VCS_RUN_JOBS must be a positive integer (got '$vcs_run_jobs')" >&2
    exit 2
  fi

  worker_count=$vcs_run_jobs
  if (( worker_count > case_count )); then
    worker_count=$case_count
  fi
  echo "VCS running $case_count JSON sequence test points with $worker_count workers."

  # Bash 4.2 on the remote host lacks `wait -n`, so distribute cases across a
  # fixed worker set. A worker continues after a failed case to retain logs for
  # the entire regression while the parent returns failure at the end.
  for ((worker = 0; worker < worker_count; ++worker)); do
    (
      worker_status=0
      for ((case_index = worker; case_index < case_count; case_index += worker_count)); do
        if ! run_one "$simv" "$coverage_template" "${cases[case_index]}"; then
          worker_status=1
        fi
      done
      exit "$worker_status"
    ) &
    worker_pids+=("$!")
  done

  for worker_pid in "${worker_pids[@]}"; do
    if ! wait "$worker_pid"; then
      status=1
    fi
  done
  if [[ "$status" -ne 0 ]]; then
    return 1
  fi
  echo "VCS completed $case_count JSON sequence test points."
}

require_rtl

case "$mode" in
  build)
    compile_simv "$project_root/build/vcs/test" off
    ;;
  test)
    build_dir="$project_root/build/vcs/test"
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_all "$build_dir/simv" "" "$project_root/cases" "$project_root/vcs/cases"
    ;;
  case)
    if [[ -z "$case_path" || ! -f "$case_path" ]]; then
      echo "error: vcs case requires an existing JSON case path" >&2
      exit 2
    fi
    build_dir="$project_root/build/vcs/test"
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_one "$build_dir/simv" "" "$(cd "$(dirname "$case_path")" && pwd)/$(basename "$case_path")"
    ;;
  nemu-golden)
    if [[ -z "$nemu_golden_library" || ! -f "$nemu_golden_library" ]]; then
      echo "error: CUTE_NEMU_GOLDEN_LIBRARY must name an existing provider" >&2
      exit 2
    fi
    build_dir="$project_root/build/vcs/nemu-golden"
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_all "$build_dir/simv" "" "$project_root/cases"
    ;;
  coverage)
    build_dir="$project_root/build/vcs/coverage"
    if [[ ! -f "$fsm_exclusions" || ! -f "$fsm_rtl_checksums" ||
          ! -f "$fsm_rtl_check" || ! -f "$fsm_report_check" ]]; then
      echo "error: FSM coverage policy files are missing" >&2
      exit 2
    fi
    bash "$fsm_rtl_check" "$fsm_rtl_checksums" "$rtl_dir"
    cmake -E remove_directory "$build_dir"
    coverage_rtl_dir="$build_dir/rtl"
    "$project_root/vcs/prepare_coverage_rtl.sh" "$rtl_dir" "$coverage_rtl_dir"
    compile_simv "$build_dir" on "$coverage_rtl_dir"
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    cmake -E make_directory "$build_dir/vdb"
    run_all "$build_dir/simv" "$build_dir/template.vdb" \
      "$project_root/cases" "$project_root/vcs/cases"
    coverage_vdbs=()
    while IFS= read -r -d '' coverage_vdb; do
      coverage_vdbs+=("$coverage_vdb")
    done < <(find "$build_dir/vdb" -mindepth 1 -maxdepth 1 -type d -name '*.vdb' -print0 | sort -z)
    if [[ "${#coverage_vdbs[@]}" -eq 0 ]]; then
      echo "error: no per-case coverage VDBs were produced" >&2
      exit 1
    fi
    urg -dir "${coverage_vdbs[@]}" -hier "$coverage_hier" \
        -elfile "$fsm_exclusions" \
        -report "$build_dir/report"
    bash "$fsm_report_check" "$build_dir/report"
    echo "VCS coverage report: $build_dir/report/dashboard.html"
    ;;
  *)
    echo "usage: $0 {build|test|case CASE.json|nemu-golden|coverage}" >&2
    exit 2
    ;;
esac
