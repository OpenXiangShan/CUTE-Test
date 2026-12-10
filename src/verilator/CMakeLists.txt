find_package(verilator CONFIG REQUIRED)

# Mill and the memory generator determine the list of RTL files.
file(GLOB rtl_sources LIST_DIRECTORIES false CONFIGURE_DEPENDS
  "${CUTE_RTL_DIR}/*.sv"
  "${CUTE_RTL_DIR}/*.v"
)

set(model_class "V${CUTE_TEST_TOP}")
set(verilate_features "")
if(CUTE_TRACE)
  list(APPEND verilate_features TRACE_VCD)
endif()
if(CUTE_COVERAGE)
  list(APPEND verilate_features COVERAGE)
endif()

set(verilator_args -Wno-fatal -Wno-WIDTH -Wno-UNOPTFLAT --bbox-unsup
  --x-assign fast --x-initial fast)
if(NOT CUTE_RTL_PRINTF)
  list(APPEND verilator_args -DPRINTF_COND=0)
endif()

# Keep generated C++ separate from the harness and its compiler warnings.
add_library(cute_model STATIC)
set_property(TARGET cute_model PROPERTY SYSTEM TRUE)
target_compile_features(cute_model PUBLIC cxx_std_17)
verilate(cute_model
  ${verilate_features}
  PREFIX "${model_class}"
  TOP_MODULE "${CUTE_TEST_TOP}"
  THREADS "${CUTE_THREADS}"
  SOURCES ${rtl_sources}
  INCLUDE_DIRS "${CUTE_RTL_DIR}"
  VERILATOR_ARGS ${verilator_args}
)

add_library(cute_verification STATIC cute_agent.cpp cute_emu.cpp sequence.cpp)
if(cute_with_l2)
  target_sources(cute_verification PRIVATE chi_sn_model.cpp)
else()
  target_sources(cute_verification PRIVATE memory_model.cpp)
endif()
target_link_libraries(cute_verification PUBLIC cute_core cute_model)
target_compile_options(cute_verification PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(cute_verification PUBLIC
  CUTE_MODEL_CLASS=${model_class}
  "CUTE_MODEL_HEADER=\"${model_class}.h\""
  CUTE_TEST_WITH_L2=$<BOOL:${cute_with_l2}>
  CUTE_VERIFICATION_TRACE=$<BOOL:${CUTE_TRACE}>
  CUTE_VERIFICATION_COVERAGE=$<BOOL:${CUTE_COVERAGE}>
)

add_executable(cute_sim main.cpp)
target_link_libraries(cute_sim PRIVATE cute_verification)

add_executable(cute_sequence_runner sequence_main.cpp)
target_link_libraries(cute_sequence_runner PRIVATE cute_verification cute_nemu_golden)

foreach(runner IN ITEMS cute_sim cute_sequence_runner)
  target_compile_options(${runner} PRIVATE -Wall -Wextra -Wpedantic)
  set_target_properties(${runner} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endforeach()

if((NOT cute_with_l2) AND (NOT CUTE_COVERAGE))
  add_library(cute_nemu_ctrl_run STATIC nemu_ctrl_runner.cpp)
  target_link_libraries(cute_nemu_ctrl_run PUBLIC cute_verification cute_nemu_ctrl)

  add_executable(cute_nemu_ctrl_runner nemu_ctrl_main.cpp)
  target_link_libraries(cute_nemu_ctrl_runner PRIVATE cute_nemu_ctrl_run)
  set_target_properties(cute_nemu_ctrl_runner PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
endif()

if(CUTE_COVERAGE)
  find_program(CUTE_VERILATOR_COVERAGE NAMES verilator_coverage
    HINTS "${VERILATOR_ROOT}/bin" REQUIRED)

  # CTest writes all coverage shards to the top-level build directory.
  add_custom_target(cute_coverage_clean
    COMMAND "${CMAKE_COMMAND}"
      "-DCOVERAGE_BINARY_DIR=${PROJECT_BINARY_DIR}"
      -P "${PROJECT_SOURCE_DIR}/cmake/clean_coverage.cmake"
    COMMENT "Removing coverage data from previous test runs"
    VERBATIM
  )

  add_custom_target(cute_coverage
    COMMAND "${CMAKE_COMMAND}"
      "-DVERILATOR_COVERAGE=${CUTE_VERILATOR_COVERAGE}"
      "-DCOVERAGE_BINARY_DIR=${PROJECT_BINARY_DIR}"
      -P "${PROJECT_SOURCE_DIR}/cmake/merge_coverage.cmake"
    COMMAND "${CMAKE_COMMAND}"
      "-DINFO_FILE=${PROJECT_BINARY_DIR}/coverage/cute.info"
      "-DHISTORY_FILE=${PROJECT_BINARY_DIR}/coverage-history.csv"
      -P "${PROJECT_SOURCE_DIR}/cmake/record_coverage.cmake"
    COMMENT "Merging and annotating Verilator coverage"
    VERBATIM
  )
endif()
