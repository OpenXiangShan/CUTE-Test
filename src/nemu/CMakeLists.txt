add_library(cute_nemu_golden STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/golden/nemu_golden_model.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/golden/nemu_golden_reference.cpp"
)
add_library(cute_nemu_ctrl STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/ctrl/nemu_ctrl_model.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/ctrl/nemu_ctrl_memory.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/ctrl/nemu_ctrl_pack.cpp"
)
foreach(adapter IN ITEMS cute_nemu_golden cute_nemu_ctrl)
  target_link_libraries(${adapter} PUBLIC cute_core PRIVATE ${CMAKE_DL_LIBS})
  target_compile_options(${adapter} PRIVATE -Wall -Wextra -Wpedantic)
endforeach()

# The standalone Make targets build both provider libraries in NEMU's tree.
set(nemu_build "${PROJECT_SOURCE_DIR}/third_party/NEMU/build")
set(nemu_artifacts "${PROJECT_BINARY_DIR}/nemu")
file(CONFIGURE OUTPUT "${nemu_artifacts}/BuildSettings.cmake" CONTENT [=[
set(nemu_golden_library "@nemu_build@/riscv64-nemu-golden-so")
set(nemu_ctrl_library "@nemu_build@/riscv64-nemu-interpreter-so")
set(nemu_workload "@PROJECT_SOURCE_DIR@/build/workloads/nemu_ctrl_smoke.bin")
]=] @ONLY)
