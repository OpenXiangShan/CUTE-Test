#!/usr/bin/env bash
set -euo pipefail

exclusions=${1:?usage: test_vcs_fsm_exclusions.sh FSM_EXCLUSIONS_EL}

awk '
  BEGIN {
    expected_module["ADataController"] = 1
    expected_module["BDataController"] = 1
    expected_module["CDataController"] = 1
    expected_module["AMemoryLoader"] = 1
    expected_module["BMemoryLoader"] = 1
    expected_module["CMemoryLoader"] = 1
    expected_module["Cute2TL"] = 1

    expected_fsm["ADataController/calculate_state"] = 1
    expected_fsm["BDataController/calculate_state"] = 1
    expected_fsm["CDataController/calculate_state"] = 1
    expected_fsm["AMemoryLoader/memoryload_state"] = 1
    expected_fsm["BMemoryLoader/memoryload_state"] = 1
    expected_fsm["CMemoryLoader/memoryload_state"] = 1
    expected_fsm["CMemoryLoader/memorystore_state"] = 1
    expected_fsm["Cute2TL/id_5_0"] = 1

    expected["ADataController/calculate_state/1->0"] = 1
    expected["ADataController/calculate_state/2->0"] = 1
    expected["ADataController/calculate_state/2->1"] = 1
    expected["ADataController/calculate_state/3->1"] = 1
    expected["BDataController/calculate_state/1->0"] = 1
    expected["BDataController/calculate_state/2->0"] = 1
    expected["BDataController/calculate_state/2->1"] = 1
    expected["BDataController/calculate_state/3->1"] = 1
    expected["CDataController/calculate_state/1->0"] = 1
    expected["CDataController/calculate_state/2->0"] = 1
    expected["CDataController/calculate_state/2->1"] = 1
    expected["CDataController/calculate_state/3->1"] = 1

    expected["AMemoryLoader/memoryload_state/1->0"] = 1
    expected["AMemoryLoader/memoryload_state/2->0"] = 1
    expected["AMemoryLoader/memoryload_state/2->1"] = 1
    expected["AMemoryLoader/memoryload_state/3->0"] = 1
    expected["AMemoryLoader/memoryload_state/3->1"] = 1
    expected["AMemoryLoader/memoryload_state/4->1"] = 1
    expected["BMemoryLoader/memoryload_state/1->0"] = 1
    expected["BMemoryLoader/memoryload_state/2->0"] = 1
    expected["BMemoryLoader/memoryload_state/2->1"] = 1
    expected["BMemoryLoader/memoryload_state/3->0"] = 1
    expected["BMemoryLoader/memoryload_state/3->1"] = 1
    expected["BMemoryLoader/memoryload_state/4->1"] = 1

    expected["CMemoryLoader/memoryload_state/1->0"] = 1
    expected["CMemoryLoader/memoryload_state/2->0"] = 1
    expected["CMemoryLoader/memoryload_state/2->1"] = 1
    expected["CMemoryLoader/memoryload_state/3->1"] = 1
    expected["CMemoryLoader/memorystore_state/1->0"] = 1
    expected["CMemoryLoader/memorystore_state/2->0"] = 1
    expected["CMemoryLoader/memorystore_state/2->1"] = 1
    expected["CMemoryLoader/memorystore_state/3->1"] = 1
  }

  /^CHECKSUM:/ {
    if ($0 !~ /^CHECKSUM: "[0-9]+ [0-9]+"$/) {
      print "error: malformed checksum: " $0 > "/dev/stderr"
      failed = 1
    }
    checksums++
  }

  /^MODULE:/ {
    module = $2
    if (!(module in expected_module)) {
      print "error: unexpected module exclusion: " module > "/dev/stderr"
      failed = 1
    }
    modules[module]++
  }

  /^Fsm / {
    fsm = $2
    fsm_key = module "/" fsm
    if (!(fsm_key in expected_fsm)) {
      print "error: unexpected complete FSM exclusion: " fsm_key > "/dev/stderr"
      failed = 1
    }
    fsms[fsm_key]++
  }

  /^Transition / {
    signature = $NF
    gsub(/"/, "", signature)
    key = module "/" fsm "/" signature
    if (!(key in expected)) {
      print "error: unexpected FSM exclusion: " key > "/dev/stderr"
      failed = 1
    }
    seen[key]++
    transitions++
  }

  END {
    if (checksums != 7) {
      print "error: expected 7 checksum-bound module blocks, got " checksums > "/dev/stderr"
      failed = 1
    }
    if (transitions != 32) {
      print "error: expected 32 transition exclusions, got " transitions > "/dev/stderr"
      failed = 1
    }
    for (key in expected) {
      if (seen[key] != 1) {
        print "error: missing or duplicate FSM exclusion: " key > "/dev/stderr"
        failed = 1
      }
    }
    for (module in expected_module) {
      if (modules[module] != 1) {
        print "error: missing or duplicate module block: " module > "/dev/stderr"
        failed = 1
      }
    }
    for (fsm_key in expected_fsm) {
      if (fsms[fsm_key] != 1) {
        print "error: missing or duplicate FSM exclusion: " fsm_key > "/dev/stderr"
        failed = 1
      }
    }
    exit failed
  }
' "$exclusions"
