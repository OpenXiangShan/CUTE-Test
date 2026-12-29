set(CUTE_VCS_JOBS "8" CACHE STRING "Parallel VCS compile jobs")
option(CUTE_VCS_FSM_EXCLUSIONS "Apply the checksum-bound FSM coverage exclusions" OFF)

if(CUTE_TRACE)
  message(FATAL_ERROR "CUTE_TRACE configures the Verilator VCD build; turn it off for VCS.")
endif()
if(NOT CUTE_VCS_JOBS MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "CUTE_VCS_JOBS must be a positive integer.")
endif()

set(rtl_filelist "${CUTE_RTL_DIR}/filelist.f")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${rtl_filelist}")
file(STRINGS "${rtl_filelist}" rtl_entries)

find_program(CUTE_VCS NAMES vcs HINTS "$ENV{VCS_HOME}/bin" REQUIRED)
if(CUTE_COVERAGE)
  find_program(CUTE_URG NAMES urg HINTS "$ENV{VCS_HOME}/bin" REQUIRED)
  find_program(CUTE_VCS_AWK NAMES awk REQUIRED)
endif()

set(core_dir "${PROJECT_SOURCE_DIR}/src/core")
set(scripts "${PROJECT_SOURCE_DIR}/cmake")
set(policy_dir "${CMAKE_CURRENT_SOURCE_DIR}/policy")
# Check early, but keep URG-only settings out of the simulator build inputs.
if(CUTE_COVERAGE AND CUTE_VCS_FSM_EXCLUSIONS)
  include("${scripts}/vcs_fsm_policy.cmake")
  cute_check_fsm_rtl("${policy_dir}" "${CUTE_RTL_DIR}")
endif()

file(GLOB_RECURSE rtl_inputs LIST_DIRECTORIES false CONFIGURE_DEPENDS
  "${CUTE_RTL_DIR}/*.sv" "${CUTE_RTL_DIR}/*.v" "${CUTE_RTL_DIR}/*.svh" "${CUTE_RTL_DIR}/*.vh")
file(GLOB dpi_headers LIST_DIRECTORIES false CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/include/*.h")
list(APPEND dpi_headers "${PROJECT_SOURCE_DIR}/third_party/nlohmann/json.hpp")
list(APPEND dpi_headers "${cute_generated_dir}/cute_msync.h" "${cute_generated_dir}/cute_msync.svh")

if(cute_with_l2)
  set(testbench "${CMAKE_CURRENT_SOURCE_DIR}/vcs_tb_l2.sv")
  set(testbench_top cute_vcs_tb_l2)
  set(sequence_dpi
    "${CMAKE_CURRENT_SOURCE_DIR}/cute_vcs_dpi_l2.cpp"
    "${core_dir}/chi_sn_core.cpp")
else()
  get_target_property(golden_sources cute_nemu_golden SOURCES)
  set(testbench "${CMAKE_CURRENT_SOURCE_DIR}/vcs_tb.sv")
  set(testbench_top cute_vcs_tb)
  set(sequence_dpi
    "${CMAKE_CURRENT_SOURCE_DIR}/cute_vcs_dpi.cpp"
    "${core_dir}/tilelink_memory.cpp"
    ${golden_sources})
endif()
list(APPEND sequence_dpi "${core_dir}/sequence_format.cpp" "${core_dir}/scoreboard.cpp")

function(cute_add_vcs_simulator target sim_dir control_mode)
  set(dpi_sources ${ARGN})
  set(simulator "${sim_dir}/simv")
  set(policy_inputs)
  if(CUTE_COVERAGE)
    list(APPEND policy_inputs "${policy_dir}/cute_coverage.hier" "${policy_dir}/exclude_nonsynth_coverage.awk")
  endif()

  # Track command changes with both Makefile and Ninja generators.
  string(JOIN "\n" compile_config "${CUTE_VCS}" "${CMAKE_CXX_COMPILER}" "${CUTE_RTL_DIR}"
    "${CUTE_VCS_JOBS}" "${CUTE_RTL_PRINTF}" "${CUTE_COVERAGE}"
    "${CUTE_VCS_AWK}" "${control_mode}" "${testbench}" "${rtl_inputs}" "${dpi_sources}")
  set(config_file "${sim_dir}/compile.flags")
  file(CONFIGURE OUTPUT "${config_file}" CONTENT "${compile_config}\n" @ONLY)

  add_custom_command(OUTPUT "${simulator}"
    COMMAND "${CMAKE_COMMAND}"
      "-DVCS=${CUTE_VCS}" "-DCXX=${CMAKE_CXX_COMPILER}" "-DJOBS=${CUTE_VCS_JOBS}"
      "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DRTL_DIR=${CUTE_RTL_DIR}" "-DSIM_DIR=${sim_dir}"
      "-DGENERATED_DIR=${cute_generated_dir}"
      "-DTESTBENCH=${testbench}" "-DTOP=${testbench_top}" "-DDPI_SOURCES=${dpi_sources}"
      "-DRTL_PRINTF=${CUTE_RTL_PRINTF}" "-DCOVERAGE=${CUTE_COVERAGE}" "-DAWK=${CUTE_VCS_AWK}"
      "-DNEMU_CTRL=${control_mode}"
      -P "${scripts}/compile_vcs.cmake"
    DEPENDS "${config_file}" "${rtl_filelist}" ${rtl_inputs} "${testbench}" ${dpi_sources}
      ${dpi_headers} ${policy_inputs} "${CUTE_VCS}" "${CMAKE_CXX_COMPILER}"
      "${scripts}/compile_vcs.cmake"
    COMMENT "Building ${target} (${CUTE_TEST_TOP})"
    VERBATIM
  )
  add_custom_target(${target} ALL DEPENDS "${simulator}")
endfunction()

cute_add_vcs_simulator(cute_vcs_sim "${PROJECT_BINARY_DIR}" OFF ${sequence_dpi})

if(CUTE_COVERAGE)
  add_custom_target(cute_coverage_clean
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${PROJECT_BINARY_DIR}/runs" "${PROJECT_BINARY_DIR}/report"
    COMMENT "Removing coverage runs and reports"
    VERBATIM
  )

  add_custom_target(cute_coverage
    COMMAND "${CMAKE_COMMAND}"
      "-DURG=${CUTE_URG}"
      "-DPOLICY_DIR=${policy_dir}" "-DFSM_EXCLUSIONS=${CUTE_VCS_FSM_EXCLUSIONS}"
      "-DRTL_DIR=${CUTE_RTL_DIR}" "-DSIM_DIR=${PROJECT_BINARY_DIR}"
      -P "${scripts}/merge_vcs_coverage.cmake"
    COMMENT "Merging VCS coverage databases with URG"
    VERBATIM
  )
elseif(NOT cute_with_l2)
  get_target_property(ctrl_sources cute_nemu_ctrl SOURCES)
  cute_add_vcs_simulator(cute_vcs_nemu_ctrl "${PROJECT_BINARY_DIR}/nemu-ctrl" ON
    "${CMAKE_CURRENT_SOURCE_DIR}/cute_vcs_nemu_ctrl_dpi.cpp"
    "${core_dir}/sequence_format.cpp" "${core_dir}/tilelink_memory.cpp"
    ${ctrl_sources})
endif()
