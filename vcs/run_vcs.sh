#!/usr/bin/env bash
set -euo pipefail

project_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cute_test_top=${CUTE_TEST_TOP:-TestTop}
rtl_dir_default="$project_root/build/rtl"
vcs_build_root_default="$project_root/build/vcs"
rtl_dir=${CUTE_VCS_RTL_DIR:-$rtl_dir_default}
vcs_build_root=${CUTE_VCS_BUILD_DIR:-$vcs_build_root_default}
mode=${1:-coverage}
case_path=${2:-}

vcs_cpp=${CUTE_VCS_CPP:-/usr/bin/g++}
vcs_jobs=${CUTE_VCS_JOBS:-16}
vcs_run_jobs=${CUTE_VCS_RUN_JOBS:-8}
nemu_golden_library=${CUTE_NEMU_GOLDEN_LIBRARY:-}
nemu_ctrl_library=${CUTE_NEMU_CTRL_LIBRARY:-}
nemu_ctrl_workload=${CUTE_NEMU_CTRL_WORKLOAD:-}
vcs_cflags="-std=c++11 -I$project_root/include -I$project_root/third_party"
coverage_hier="$project_root/vcs/cute_coverage.hier"
fsm_exclusions="$project_root/vcs/fsm_exclusions.el"
fsm_rtl_checksums="$project_root/vcs/fsm_exclusions.sha256"
fsm_rtl_check="$project_root/vcs/check_fsm_exclusion_rtl.sh"
fsm_report_check="$project_root/vcs/check_fsm_coverage_report.sh"

require_rtl() {
  if [[ ! -f "$rtl_dir/$cute_test_top.sv" || ! -f "$rtl_dir/filelist.f" ]]; then
    echo "error: generated RTL for $cute_test_top is missing at $rtl_dir; run make CUTE_PATH=/path/to/CUTE CUTE_TEST_TOP=$cute_test_top rtl first" >&2
    exit 2
  fi
  if ! grep -Fxq "$cute_test_top.sv" "$rtl_dir/filelist.f"; then
    echo "error: $rtl_dir/filelist.f does not select $cute_test_top; regenerate RTL with CUTE_TEST_TOP=$cute_test_top" >&2
    exit 2
  fi
}

compile_simv() {
  local build_dir=$1
  local coverage=$2
  local compile_rtl_dir=${3:-$rtl_dir}
  local runner=${4:-sequence}
  local compile_cflags="$vcs_cflags"
  local link_flags="-ldl"
  if [[ "$runner" == "nemu-ctrl" ]]; then
    compile_cflags="$compile_cflags -pthread"
    link_flags="$link_flags -pthread"
  fi

  # Testbench + DPI sources are selected by the elaborated top. The L2 DUT
  # has no TileLink slave port and no matrix side door: its runner talks to
  # the CHI SN model (ChiSnCore) instead of the TileLink memory.
  local tb_file tb_top
  local -a tb_sources=()
  if [[ "$cute_test_top" == "TestTopWithL2" ]]; then
    tb_file="$project_root/vcs/vcs_tb_l2.sv"
    tb_top="cute_vcs_tb_l2"
    tb_sources=("$project_root/vcs/cute_vcs_dpi_l2.cpp"
                "$project_root/src/sequence_format.cpp"
                "$project_root/src/scoreboard.cpp"
                "$project_root/src/chi_sn_core.cpp")
  else
    tb_file="$project_root/vcs/vcs_tb.sv"
    tb_top="cute_vcs_tb"
    if [[ "$runner" == "nemu-ctrl" ]]; then
      tb_sources=("$project_root/vcs/cute_vcs_nemu_ctrl_dpi.cpp"
                  "$project_root/src/nemu_ctrl_model.cpp"
                  "$project_root/src/nemu_ctrl_memory.cpp"
                  "$project_root/src/nemu_ctrl_pack.cpp"
                  "$project_root/src/sequence_format.cpp"
                  "$project_root/src/tilelink_memory.cpp")
    else
      tb_sources=("$project_root/vcs/cute_vcs_dpi.cpp"
                  "$project_root/src/sequence_format.cpp"
                  "$project_root/src/scoreboard.cpp"
                  "$project_root/src/nemu_golden_model.cpp"
                  "$project_root/src/nemu_golden_reference.cpp"
                  "$project_root/src/tilelink_memory.cpp")
    fi
  fi

  mkdir -p "$build_dir"
  # VCS does not track C++ header dependencies in its -Mdir cache. Rebuild the
  # derived C++ objects so header changes cannot leave stale objects at link time.
  cmake -E remove_directory "$build_dir/csrc"

  # Behavioral models for the separated SRAM macros (array.sv instantiates
  # array_ext, array_N.sv instantiates array_N_ext, ...). VCS resolves nothing
  # on its own, so every generated *_ext.v must be on the command line; the
  # plain TestTop only had two while TestTopWithL2 adds the L2 SRAMs.
  local -a ext_models=()
  local ext_file
  while IFS= read -r ext_file; do
    ext_models+=("$ext_file")
  done < <(cd "$compile_rtl_dir" && ls array*_ext.v 2>/dev/null | sort)
  if [[ ${#ext_models[@]} -eq 0 ]]; then
    echo "error: no array*_ext.v behavioral models found in $compile_rtl_dir" >&2
    exit 2
  fi

  local -a command=(
    vcs -full64 -cpp "$vcs_cpp" -CFLAGS "$compile_cflags"
    -sverilog -timescale=1ns/1ps +define+PRINTF_COND=0 -j "$vcs_jobs"
  )
  if [[ "$runner" == "nemu-ctrl" ]]; then
    command+=(+define+CUTE_NEMU_CTRL)
  fi
  if [[ "$coverage" == on ]]; then
    if [[ ! -f "$coverage_hier" ]]; then
      echo "error: coverage hierarchy file is missing: $coverage_hier" >&2
      exit 2
    fi
    command+=(-cm line+cond+fsm+tgl -cm_hier "$coverage_hier"
              -cm_dir "$build_dir/template.vdb")
  fi
  command+=(-f filelist.f "${ext_models[@]}"
            "$tb_file" "${tb_sources[@]}"
            -top "$tb_top" -Mdir="$build_dir/csrc" -o "$build_dir/simv"
            -LDFLAGS "$link_flags"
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

if [[ "$mode" == mxfp4-test && "$cute_test_top" != TestTop ]]; then
  echo "error: mxfp4-test requires CUTE_TEST_TOP=TestTop and MXFP4-enabled RTL" >&2
  exit 2
fi

require_rtl

if [[ "$cute_test_top" == "TestTopWithL2" ]]; then
  case "$mode" in
    nemu-golden|nemu-ctrl|coverage|coverage-baseline)
      echo "error: mode '$mode' is not supported for CUTE_TEST_TOP=$cute_test_top yet" >&2
      exit 2
      ;;
  esac
fi

mxfp4_case_dir="$project_root/cases/mxfp4"
sequence_case_dirs=("$project_root/cases")
if [[ "$cute_test_top" != "TestTopWithL2" ]]; then
  # The L2 runner lacks the transport hooks and its current RTL lacks MXFP4.
  sequence_case_dirs+=("$project_root/vcs/cases")
  if [[ "${CUTE_MXFP4:-OFF}" == ON ]]; then
    sequence_case_dirs+=("$mxfp4_case_dir")
  fi
fi

case "$mode" in
  build)
    compile_simv "$vcs_build_root/test" off
    ;;
  test|mxfp4-test)
    build_dir="$vcs_build_root/$mode"
    if [[ "$mode" == mxfp4-test ]]; then
      sequence_case_dirs=("$mxfp4_case_dir")
    fi
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_all "$build_dir/simv" "" "${sequence_case_dirs[@]}"
    ;;
  case)
    if [[ -z "$case_path" || ! -f "$case_path" ]]; then
      echo "error: vcs case requires an existing JSON case path" >&2
      exit 2
    fi
    build_dir="$vcs_build_root/test"
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_one "$build_dir/simv" "" "$(cd "$(dirname "$case_path")" && pwd)/$(basename "$case_path")"
    ;;
  nemu-golden)
    if [[ -z "$nemu_golden_library" || ! -f "$nemu_golden_library" ]]; then
      echo "error: CUTE_NEMU_GOLDEN_LIBRARY must name an existing provider" >&2
      exit 2
    fi
    build_dir="$vcs_build_root/nemu-golden"
    compile_simv "$build_dir" off
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    run_all "$build_dir/simv" "" "$project_root/cases"
    ;;
  nemu-ctrl)
    if [[ -z "$nemu_ctrl_library" || ! -f "$nemu_ctrl_library" ]]; then
      echo "error: CUTE_NEMU_CTRL_LIBRARY must name an existing provider" >&2
      exit 2
    fi
    if [[ -z "$nemu_ctrl_workload" || ! -f "$nemu_ctrl_workload" ]]; then
      echo "error: CUTE_NEMU_CTRL_WORKLOAD must name an existing image" >&2
      exit 2
    fi
    build_dir="$vcs_build_root/nemu-ctrl"
    compile_simv "$build_dir" off "$rtl_dir" nemu-ctrl
    log_file="$build_dir/nemu-ctrl.log"
    # Use a fresh directory per invocation. On NFS, an unlinked log still held
    # by a previous simulator becomes a .nfs* file and prevents remove_directory.
    run_dir="$build_dir/run-$$"
    cmake -E make_directory "$run_dir"
    (
      cd "$run_dir"
      "$build_dir/simv" \
        "+CUTE_NEMU_CTRL=$nemu_ctrl_library" \
        "+CUTE_WORKLOAD=$nemu_ctrl_workload"
    ) 2>&1 | tee "$log_file"
    if grep -q 'Fatal:' "$log_file"; then
      echo "error: VCS NEMU ctrl run failed; see $log_file" >&2
      exit 1
    fi
    if ! grep -m 1 'nemu-ctrl: ok; accepted ' "$log_file"; then
      echo "error: VCS NEMU ctrl run produced no completion result; see $log_file" >&2
      exit 1
    fi
    ;;
  coverage|coverage-baseline)
    if [[ "$mode" == coverage ]]; then
      build_dir="$vcs_build_root/coverage"
      if [[ ! -f "$fsm_exclusions" || ! -f "$fsm_rtl_checksums" ||
            ! -f "$fsm_rtl_check" || ! -f "$fsm_report_check" ]]; then
        echo "error: FSM coverage policy files are missing" >&2
        exit 2
      fi
      bash "$fsm_rtl_check" "$fsm_rtl_checksums" "$rtl_dir"
      cmake -E remove_directory "$build_dir"
    else
      mkdir -p "$vcs_build_root/coverage-baseline"
      build_dir=$(mktemp -d "$vcs_build_root/coverage-baseline/run.XXXXXX")
      echo "VCS coverage baseline output: $build_dir"
    fi
    coverage_rtl_dir="$build_dir/rtl"
    "$project_root/vcs/prepare_coverage_rtl.sh" "$rtl_dir" "$coverage_rtl_dir"
    compile_simv "$build_dir" on "$coverage_rtl_dir"
    export CUTE_VCS_LOG_DIR="$build_dir/logs"
    cmake -E make_directory "$build_dir/vdb"
    run_all "$build_dir/simv" "$build_dir/template.vdb" \
      "${sequence_case_dirs[@]}"
    coverage_vdbs=()
    while IFS= read -r -d '' coverage_vdb; do
      coverage_vdbs+=("$coverage_vdb")
    done < <(find "$build_dir/vdb" -mindepth 1 -maxdepth 1 -type d -name '*.vdb' -print0 | sort -z)
    if [[ "${#coverage_vdbs[@]}" -eq 0 ]]; then
      echo "error: no per-case coverage VDBs were produced" >&2
      exit 1
    fi
    urg_command=(urg -dir "${coverage_vdbs[@]}" -hier "$coverage_hier")
    if [[ "$mode" == coverage ]]; then
      urg_command+=(-elfile "$fsm_exclusions")
    fi
    "${urg_command[@]}" -report "$build_dir/report"
    if [[ "$mode" == coverage ]]; then
      bash "$fsm_report_check" "$build_dir/report"
      echo "VCS coverage report: $build_dir/report/dashboard.html"
    else
      echo "VCS coverage baseline (no FSM exclusions): $build_dir/report/dashboard.html"
    fi
    ;;
  *)
    echo "usage: $0 {build|test|mxfp4-test|case CASE.json|nemu-golden|nemu-ctrl|coverage|coverage-baseline}" >&2
    exit 2
    ;;
esac
