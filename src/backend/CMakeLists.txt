target_sources(quantapdf_backend PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/builtin_backend.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/builtin_page_view.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_document.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_edit_content.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_redact.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_images.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_image_stream.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_page_ir.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_source_text.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_graph.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_graph_write.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_graph_replay.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_graph_stream.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_text.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/qpdf_composer.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/composer_text_layout.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/ttf_font.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/secure_random.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/jpeg_validator.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/jpeg_encoder.cpp")

if(WIN32)
  target_sources(quantapdf_backend PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/installed_cjk_font.cpp")
  target_link_libraries(quantapdf_backend PRIVATE gdi32)
endif()
