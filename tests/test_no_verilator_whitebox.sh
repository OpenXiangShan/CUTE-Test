#!/usr/bin/env bash
set -euo pipefail

project_root="${1:?project root is required}"

if rg -n \
  -g '!test_no_verilator_whitebox.sh' \
  'VTestTop___024root|VTestTop_[A-Za-z0-9_]+\.h|\.rootp\b|->rootp\b|__PVT__' \
  "$project_root/tests" "$project_root/src" "$project_root/include"; then
  echo "error: C++ verification code must not access Verilator-generated internals" >&2
  exit 1
fi
