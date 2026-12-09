cmake_minimum_required(VERSION 3.27)

# VCS resolves filelist.f relative to its working directory. Use a private copy
# so compiler files and coverage pragmas never modify generated source RTL.
set(staged_rtl "${SIM_DIR}/rtl")
file(REAL_PATH "${RTL_DIR}" source_rtl)
file(REAL_PATH "${staged_rtl}" staged_real_path)
cmake_path(IS_PREFIX source_rtl "${staged_real_path}" stage_inside_source)
cmake_path(IS_PREFIX staged_real_path "${source_rtl}" source_inside_stage)
if(NOT IS_ABSOLUTE "${SIM_DIR}" OR stage_inside_source OR source_inside_stage)
  message(FATAL_ERROR "VCS requires a build directory separate from the source RTL.")
endif()

set(policy_dir "${SOURCE_DIR}/src/vcs")
if(COVERAGE AND FSM_EXCLUSIONS)
  include("${CMAKE_CURRENT_LIST_DIR}/VcsFsmPolicy.cmake")
  cute_check_fsm_rtl("${policy_dir}" "${source_rtl}")
endif()

# VCS's csrc cache does not reliably track DPI header changes.
file(REMOVE "${SIM_DIR}/simv")
file(REMOVE_RECURSE "${SIM_DIR}/csrc" "${SIM_DIR}/simv.daidir" "${SIM_DIR}/template.vdb" "${staged_rtl}")
file(COPY "${source_rtl}/" DESTINATION "${staged_rtl}" PATTERN ".generated-*" EXCLUDE)

file(GLOB sram_models RELATIVE "${staged_rtl}" "${staged_rtl}/array*_ext.v")
if(NOT sram_models)
  message(FATAL_ERROR "No generated array*_ext.v SRAM models in '${source_rtl}'.")
endif()

set(cpp_flags "-std=c++11 -I\"${SOURCE_DIR}/include\" -I\"${SOURCE_DIR}/third_party\"")
set(link_flags "-ldl")
set(vcs_flags -full64 -cpp "${CXX}" -sverilog -timescale=1ns/1ps -j "${JOBS}")
if(NOT RTL_PRINTF)
  list(APPEND vcs_flags +define+PRINTF_COND=0)
endif()
if(NEMU_CTRL)
  list(APPEND vcs_flags +define+CUTE_NEMU_CTRL)
  string(APPEND cpp_flags " -pthread")
  string(APPEND link_flags " -pthread")
endif()

if(COVERAGE)
  # Exclude non-synthesis blocks from metrics without disabling assertions.
  file(GLOB_RECURSE hdl LIST_DIRECTORIES false "${staged_rtl}/*.sv" "${staged_rtl}/*.v")
  set(coverage_pragma "")
  foreach(path IN LISTS hdl)
    execute_process(COMMAND "${AWK}" -f "${policy_dir}/exclude_nonsynth_coverage.awk" "${path}"
      OUTPUT_FILE "${path}.filtered" COMMAND_ERROR_IS_FATAL ANY)
    file(RENAME "${path}.filtered" "${path}")
    if(NOT coverage_pragma)
      file(STRINGS "${path}" coverage_pragma LIMIT_COUNT 1 REGEX "^[ \t]*//VCS coverage off$")
    endif()
  endforeach()
  if(NOT coverage_pragma)
    message(FATAL_ERROR "No firtool-emitted non-synthesis blocks found in '${source_rtl}'.")
  endif()
  list(APPEND vcs_flags -cm line+cond+fsm+tgl -cm_hier "${policy_dir}/cute_coverage.hier"
    -cm_dir "${SIM_DIR}/template.vdb")
endif()

execute_process(
  COMMAND "${VCS}" ${vcs_flags} -CFLAGS "${cpp_flags}" -LDFLAGS "${link_flags}"
    -f filelist.f ${sram_models} "${TESTBENCH}" ${DPI_SOURCES}
    -top "${TOP}" "-Mdir=${SIM_DIR}/csrc" -o "${SIM_DIR}/simv" -l "${SIM_DIR}/compile.log"
  WORKING_DIRECTORY "${staged_rtl}"
  RESULT_VARIABLE status
)
if(NOT status STREQUAL "0" OR NOT EXISTS "${SIM_DIR}/simv" OR
    (COVERAGE AND NOT IS_DIRECTORY "${SIM_DIR}/template.vdb"))
  file(REMOVE "${SIM_DIR}/simv")
  message(FATAL_ERROR "VCS did not produce the simulator and requested coverage data (${status}); see ${SIM_DIR}/compile.log.")
endif()
