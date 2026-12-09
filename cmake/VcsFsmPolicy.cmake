# URG can silently ignore obsolete exclusions, so bind them to reviewed RTL.
function(cute_check_fsm_rtl policy_dir rtl_dir)
  file(STRINGS "${policy_dir}/fsm_exclusions.el" expected_modules REGEX "^MODULE: ")
  list(TRANSFORM expected_modules REPLACE "^MODULE: (.*)$" "\\1.sv")
  file(STRINGS "${policy_dir}/fsm_exclusions.sha256" checksums)
  set(reviewed_modules)
  foreach(entry IN LISTS checksums)
    if(NOT entry MATCHES "^([0-9a-f]+)  ([A-Za-z0-9_]+\\.sv)$")
      message(FATAL_ERROR "Invalid FSM checksum entry: ${entry}")
    endif()
    set(expected "${CMAKE_MATCH_1}")
    set(module "${CMAKE_MATCH_2}")
    list(APPEND reviewed_modules "${module}")
    set(path "${rtl_dir}/${module}")
    if(EXISTS "${path}")
      file(SHA256 "${path}" actual)
      if(actual STREQUAL expected)
        continue()
      endif()
    endif()
    message(FATAL_ERROR "FSM exclusions do not match '${path}'. Re-run without CUTE_VCS_FSM_EXCLUSIONS or review the exclusions for this RTL.")
  endforeach()
  list(SORT expected_modules)
  list(SORT reviewed_modules)
  if(NOT reviewed_modules OR NOT reviewed_modules STREQUAL expected_modules)
    message(FATAL_ERROR "The FSM checksum manifest must cover exactly the excluded modules.")
  endif()
endfunction()

function(cute_check_fsm_report report awk)
  file(GLOB modules LIST_DIRECTORIES false "${report}/mod*.html")
  if(NOT modules)
    message(FATAL_ERROR "Missing URG module reports in '${report}'.")
  endif()
  execute_process(COMMAND "${awk}" [=[
    /<caption><b>Summary for FSM ::/ { fsms++ }
    /<td>Transitions<\/td>/ {
      getline; gsub(/<[^>]*>/, ""); total += $0
      getline; gsub(/<[^>]*>/, ""); covered += $0
    }
    END { printf "%d FSMs, %d/%d transitions", fsms, covered, total }
  ]=] ${modules} OUTPUT_VARIABLE totals COMMAND_ERROR_IS_FATAL ANY)
  if(NOT totals STREQUAL "7 FSMs, 32/32 transitions")
    message(FATAL_ERROR "FSM coverage policy mismatch: expected 7 FSMs, 32/32 transitions; found ${totals}.")
  endif()
endfunction()
