#!/usr/bin/env bash
set -euo pipefail

project_root="${1:?project root is required}"

status=0
grep -rnIE --exclude=test_no_verilator_whitebox.sh \
  'VTestTop(WithL2)?_[[:alnum:]_]+\.h|\.rootp\b|->rootp\b|__PVT__' \
  "$project_root/tests" "$project_root/src" "$project_root/include" || status=$?
case "$status" in
  0) echo "error: C++ verification code must not access Verilator-generated internals" >&2; exit 1 ;;
  1) exit 0 ;;
  *) exit "$status" ;;
esac
