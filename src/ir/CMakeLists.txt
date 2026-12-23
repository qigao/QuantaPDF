# Source parsing and native export both own transient IR in the backend.
target_sources(quantapdf_backend PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ir.c")
target_sources(quantapdf PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_content_ir.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_content_ir.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_graphics_state.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_graphics_state.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_path_lowering.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/pdf_path_lowering.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/ir.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/composer_operations.h")
