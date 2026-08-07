#!/usr/bin/env bash
set -euo pipefail

report_dir=${1:?usage: check_fsm_coverage_report.sh URG_REPORT_DIR}

if [[ ! -d "$report_dir" ]]; then
  echo "error: URG report directory is missing: $report_dir" >&2
  exit 1
fi

shopt -s nullglob
module_reports=("$report_dir"/mod*.html)
if [[ "${#module_reports[@]}" -eq 0 ]]; then
  echo "error: URG module reports are missing from $report_dir" >&2
  exit 1
fi

read -r fsm_count transition_total transition_covered < <(
  awk '
    /<caption><b>Summary for FSM ::/ {
      fsm_count++
    }
    /<td>Transitions<\/td>/ {
      getline
      gsub(/<[^>]*>/, "")
      transition_total += $0
      getline
      gsub(/<[^>]*>/, "")
      transition_covered += $0
    }
    END {
      print fsm_count + 0, transition_total + 0, transition_covered + 0
    }
  ' "${module_reports[@]}"
)

if [[ "$fsm_count" -ne 7 || "$transition_total" -ne 32 ||
      "$transition_covered" -ne 32 ]]; then
  echo "error: FSM coverage policy mismatch: expected 7 FSMs and 32/32 transitions," >&2
  echo "       got $fsm_count FSMs and $transition_covered/$transition_total transitions" >&2
  echo "       regenerate and review vcs/fsm_exclusions.el for the current RTL" >&2
  exit 1
fi

echo "FSM coverage policy: $fsm_count FSMs, $transition_covered/$transition_total transitions."
