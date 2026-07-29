#!/usr/bin/env bash
set -euo pipefail

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
rtl_dir="$project_root/build/rtl"
mode=${1:-coverage}
case_path=${2:-}

vcs_cpp=${CUTE_VCS_CPP:-/usr/bin/g++}
vcs_jobs=${CUTE_VCS_JOBS:-16}
vcs_cflags="-std=c++11 -I$project_root/include -I$project_root/third_party"

require_rtl() {
  if [[ ! -f "$rtl_dir/TestTop.sv" || ! -f "$rtl_dir/filelist.f" ]]; then
    echo "error: generated RTL is missing at $rtl_dir; run make CUTE_PATH=/path/to/CUTE rtl first" >&2
    exit 2
  fi
}

compile_simv() {
  local build_dir=$1
  local coverage=$2

  mkdir -p "$build_dir"
  # VCS does not track C++ header dependencies in its -Mdir cache. Rebuild the
  # derived C++ objects so header changes cannot leave stale objects at link time.
  cmake -E remove_directory "$build_dir/csrc"
  local -a command=(
    vcs -full64 -cpp "$vcs_cpp" -CFLAGS "$vcs_cflags"
    -sverilog -timescale=1ns/1ps -j "$vcs_jobs"
  )
  if [[ "$coverage" == on ]]; then
    command+=(-cm line+cond+fsm+tgl -cm_dir "$build_dir/coverage.vdb")
  fi
  command+=(-f filelist.f array_ext.v array_0_ext.v
            "$project_root/vcs/vcs_tb.sv" "$project_root/vcs/cute_vcs_dpi.cpp"
            "$project_root/src/sequence_format.cpp" "$project_root/src/scoreboard.cpp"
            "$project_root/src/tilelink_memory.cpp"
            -top cute_vcs_tb -Mdir="$build_dir/csrc" -o "$build_dir/simv"
            -l "$build_dir/compile.log")

  (
    cd "$rtl_dir"
    "${command[@]}"
  )
}

run_one() {
  local simv=$1
  local coverage_dir=$2
  local case_file=$3
  local case_name
  case_name=$(basename "${case_file%.json}")
  local log_dir=${CUTE_VCS_LOG_DIR:?CUTE_VCS_LOG_DIR must be set by the selected mode}
  local log_file="$log_dir/$case_name.log"
  local simv_dir
  simv_dir=$(dirname "$simv")

  mkdir -p "$log_dir"

  if [[ -n "$coverage_dir" ]]; then
    if ! (
      cd "$simv_dir"
      "$simv" -cm line+cond+fsm+tgl -cm_dir "$coverage_dir" \
        -cm_name "$case_name" "+CUTE_CASE=$case_file"
    ) >"$log_file" 2>&1; then
      echo "error: VCS exited unsuccessfully for $case_name; see $log_file" >&2
      tail -n 80 "$log_file" >&2
      return 1
    fi
  else
    if ! (
      cd "$simv_dir"
      "$simv" "+CUTE_CASE=$case_file"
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
  local coverage_dir=$2
  local case_file
  local count=0

  while IFS= read -r -d '' case_file; do
    run_one "$simv" "$coverage_dir" "$case_file"
    count=$((count + 1))
  done < <(find "$project_root/cases" -maxdepth 1 -type f -name '*.json' -print0 | sort -z)

  if [[ "$count" -eq 0 ]]; then
    echo "error: no JSON sequence cases found in $project_root/cases" >&2
    exit 2
  fi
  echo "VCS completed $count JSON sequence test points."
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
    run_all "$build_dir/simv" ""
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
  coverage)
    build_dir="$project_root/build/vcs/coverage"
    cmake -E remove_directory "$build_dir"
    compile_simv "$build_dir" on
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_all "$build_dir/simv" "$build_dir/coverage.vdb"
    urg -dir "$build_dir/coverage.vdb" -report "$build_dir/report"
    echo "VCS coverage report: $build_dir/report/dashboard.html"
    ;;
  *)
    echo "usage: $0 {build|test|case CASE.json|coverage}" >&2
    exit 2
    ;;
esac
