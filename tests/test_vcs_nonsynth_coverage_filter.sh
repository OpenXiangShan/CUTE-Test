#!/usr/bin/env bash
set -euo pipefail

filter=${1:?usage: test_vcs_nonsynth_coverage_filter.sh FILTER_AWK}
test_dir=$(mktemp -d)
trap 'cmake -E remove_directory "$test_dir"' EXIT

input="$test_dir/input.sv"
output="$test_dir/output.sv"
stripped="$test_dir/stripped.sv"

cat >"$input" <<'EOF'
module Example(input logic clock, reset, bad, noisy, output logic result);
  assign result = bad;
  `ifndef SYNTHESIS
    always @(posedge clock) begin
      if (noisy)
        $fwrite(32'h80000002, "debug only\n");
    end
  `endif // not def SYNTHESIS
  `ifndef SYNTHESIS
    always @(posedge clock) begin
      `ifdef ASSERT_VERBOSE_COND
        if (`ASSERT_VERBOSE_COND && bad)
      `else
        if (bad)
      `endif
          $error("Assertion failed: bad must remain false\n");
    end
  `endif // not def SYNTHESIS
  `ifndef SYNTHESIS
    always @(posedge clock) begin
      if (reset)
        $error("Assertion failed: reset must remain false\n");
    end
  `endif // not def SYNTHESIS
endmodule
EOF

awk -f "$filter" "$input" >"$output"
sed '/^[[:space:]]*\/\/VCS coverage \(off\|on\)[[:space:]]*$/d' "$output" >"$stripped"
cmp "$input" "$stripped"

off_count=$(grep -c '^[[:space:]]*//VCS coverage off$' "$output")
on_count=$(grep -c '^[[:space:]]*//VCS coverage on$' "$output")
if [[ "$off_count" -ne 3 || "$on_count" -ne 3 ]]; then
  echo "error: expected three balanced non-synthesis coverage pragma pairs" >&2
  exit 1
fi
assign_line=$(grep -n 'assign result = bad' "$output" | cut -d: -f1)
first_off_line=$(grep -n -m 1 '^[[:space:]]*//VCS coverage off$' "$output" | cut -d: -f1)
if [[ "$assign_line" -ge "$first_off_line" ]]; then
  echo "error: synthesizable code was excluded" >&2
  exit 1
fi
