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
