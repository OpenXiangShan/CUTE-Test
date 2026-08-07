#!/usr/bin/env bash
set -euo pipefail

checksum_file=${1:?usage: check_fsm_exclusion_rtl.sh CHECKSUM_FILE RTL_DIR}
rtl_dir=${2:?usage: check_fsm_exclusion_rtl.sh CHECKSUM_FILE RTL_DIR}

if [[ ! -f "$checksum_file" || ! -d "$rtl_dir" ]]; then
  echo "error: FSM exclusion RTL checksum inputs are missing" >&2
  exit 1
fi
checksum_file="$(cd -- "$(dirname -- "$checksum_file")" && pwd)/$(basename -- "$checksum_file")"
expected_files=(
  ADataController.sv
  BDataController.sv
  BMemoryLoader.sv
  CDataController.sv
  MultiChannelsABMemLoader_AML_8bank_8req_1resp.sv
  MultiChannelsCMemLoader.sv
)
if ! diff -u \
    <(printf '%s\n' "${expected_files[@]}" | sort) \
    <(awk '{print $2}' "$checksum_file" | sort); then
  echo "error: FSM exclusion checksum manifest must list exactly the reviewed RTL modules" >&2
  exit 1
fi

(
  cd "$rtl_dir"
  sha256sum --check "$checksum_file"
)
