add_custom_target(cute_coverage_clean
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "${PROJECT_BINARY_DIR}/runs" "${PROJECT_BINARY_DIR}/report"
  COMMENT "Removing coverage runs and reports"
  VERBATIM
)

add_custom_target(cute_coverage
  COMMAND "${CMAKE_COMMAND}"
    "-DURG=${CUTE_URG}" "-DAWK=${CUTE_VCS_AWK}"
    "-DPOLICY_DIR=${policy_dir}" "-DFSM_EXCLUSIONS=${CUTE_VCS_FSM_EXCLUSIONS}"
    "-DRTL_DIR=${CUTE_RTL_DIR}" "-DSIM_DIR=${PROJECT_BINARY_DIR}"
    -P "${CMAKE_CURRENT_LIST_DIR}/MergeVcsCoverage.cmake"
  COMMENT "Merging VCS coverage databases with URG"
  VERBATIM
)
