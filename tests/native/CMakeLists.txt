# Native-only conformance: no PDFium link, headers, runtime or oracle.
# The full public renderer has a strict Source V10 subset; unsupported
# operations are tested as errors, not redirected to another backend.
function(quantapdf_native_test target source)
  add_executable(${target} "${PROJECT_SOURCE_DIR}/tests/${source}" ${ARGN})
  target_include_directories(${target} PRIVATE
    "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src")
  target_compile_features(${target} PRIVATE c_std_11)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  if(UNIX)
    target_link_libraries(${target} PRIVATE m)
  endif()
  add_test(NAME ${target} COMMAND ${target})
  set_tests_properties(${target} PROPERTIES TIMEOUT 40
    LABELS "conformance;native;no-pdfium")
endfunction()

set(quantapdf_scene_sources
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster_v1.c"
  "${PROJECT_SOURCE_DIR}/src/render/ir_stroke_polyline_v1.c")

quantapdf_native_test(quantapdf_native_device_plan
  test_native_device_plan.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
quantapdf_native_test(quantapdf_native_clip_dag
  test_ir_clip_dag_v3.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c"
  "${PROJECT_SOURCE_DIR}/src/render/ir_clip_dag_v3.c"
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c")
quantapdf_native_test(quantapdf_native_scoped_mixed
  test_ir_raster_scoped_mixed_v5.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
quantapdf_native_test(quantapdf_native_device_ir
  test_native_device_ir_v1.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
quantapdf_native_test(quantapdf_native_stroke_polyline
  test_ir_stroke_polyline_v1.c
  "${PROJECT_SOURCE_DIR}/src/render/ir_scoped_operations_v1.c"
  "${PROJECT_SOURCE_DIR}/src/render/ir_clip_dag_v3.c"
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
quantapdf_native_test(quantapdf_native_rgb
  test_native_backend_rgb_v1.c
  $<TARGET_OBJECTS:quantapdf_native_rgb_objects>)
quantapdf_native_test(quantapdf_native_raw_images
  test_ir_raster_image_v1.c
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster_image_v1.c"
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c")

# Public C11 render_page must use native pixels from a real, qpdf-authored
# PDF; the test owns its exact RGB goldens and checks unsupported input.
# It NEVER imports PDFium and never compares two rendering engines.
add_executable(quantapdf_native_public_render
  test_public_native_render.cpp test_native_form_xobjects.cpp test_native_affine_text.cpp
  test_native_inline_images.cpp test_native_font_mapping.cpp test_native_content_edit.cpp)
target_compile_features(quantapdf_native_public_render PRIVATE cxx_std_20)
target_include_directories(quantapdf_native_public_render PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(quantapdf_native_public_render PRIVATE QUANTAPDF_TESTING=1)
add_test(NAME quantapdf.native_opened_document
  COMMAND quantapdf_native_public_render --opened-document)
set_tests_properties(quantapdf.native_opened_document PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;document")
add_test(NAME quantapdf.native_content_streams
  COMMAND quantapdf_native_public_render --content-streams)
set_tests_properties(quantapdf.native_content_streams PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;content-streams")
add_test(NAME quantapdf.native_composer_state
  COMMAND quantapdf_native_public_render --composer-state)
set_tests_properties(quantapdf.native_composer_state PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;composer;current-api")
add_test(NAME quantapdf.native_content_edit
  COMMAND quantapdf_native_public_render --content-edit)
set_tests_properties(quantapdf.native_content_edit PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;edit;current-api")
add_test(NAME quantapdf.native_composer_geometry
  COMMAND quantapdf_native_public_render --composer-geometry)
set_tests_properties(quantapdf.native_composer_geometry PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;composer;current-api")
# Ordinary Fill keeps one page path owner on both sides of Text objects.
foreach(kind IN ITEMS fill clip)
  add_test(NAME quantapdf.native_fractional_${kind}
    COMMAND quantapdf_native_public_render --fractional-${kind})
  set_tests_properties(quantapdf.native_fractional_${kind} PROPERTIES
    TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;fractional-path")
endforeach()
add_test(NAME quantapdf.native_text_paths
  COMMAND quantapdf_native_public_render --text-paths)
foreach(primitive IN ITEMS cubic v y continued)
  add_test(NAME quantapdf.native_text_paths_${primitive}
    COMMAND quantapdf_native_public_render --text-paths-${primitive})
  set_tests_properties(quantapdf.native_text_paths_${primitive} PROPERTIES
    TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;text-path")
endforeach()
add_test(NAME quantapdf.native_text_path_empty
  COMMAND quantapdf_native_public_render --text-path-empty)
add_test(NAME quantapdf.native_text_path_state
  COMMAND quantapdf_native_public_render --text-path-state)
set_tests_properties(quantapdf.native_text_paths quantapdf.native_text_path_empty
  quantapdf.native_text_path_state PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;text-path")

add_test(NAME quantapdf.native_empty_subpaths
  COMMAND quantapdf_native_public_render --empty-subpaths)
set_tests_properties(quantapdf.native_empty_subpaths PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;path-state")
add_test(NAME quantapdf.native_close_current_point
  COMMAND quantapdf_native_public_render --close-current-point)
set_tests_properties(quantapdf.native_close_current_point PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;path-state")
add_test(NAME quantapdf.native_continued_subpaths
  COMMAND quantapdf_native_public_render --continued-subpaths)
set_tests_properties(quantapdf.native_continued_subpaths PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;path-state")
add_test(NAME quantapdf.native_clip_paths
  COMMAND quantapdf_native_public_render --clip-paths)
set_tests_properties(quantapdf.native_clip_paths PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;clip-paths")
add_test(NAME quantapdf.native_path_boundaries
  COMMAND quantapdf_native_public_render --path-boundaries)
set_tests_properties(quantapdf.native_path_boundaries PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;coordinate-boundaries")
add_test(NAME quantapdf.native_parity_stress
  COMMAND quantapdf_native_public_render --parity-stress)
set_tests_properties(quantapdf.native_parity_stress PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;parity-lifetime")
add_test(NAME quantapdf.native_multi_contour_three
  COMMAND quantapdf_native_public_render --multi-contour-three)
set_tests_properties(quantapdf.native_multi_contour_three PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;multi-contour")
add_test(NAME quantapdf.native_multi_contour_many
  COMMAND quantapdf_native_public_render --multi-contour-many)
set_tests_properties(quantapdf.native_multi_contour_many PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;multi-contour")
add_test(NAME quantapdf.native_multi_contour_fill
  COMMAND quantapdf_native_public_render --multi-contour)
set_tests_properties(quantapdf.native_multi_contour_fill PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;multi-contour")
add_test(NAME quantapdf.native_path_commands
  COMMAND quantapdf_native_public_render --path-commands)
set_tests_properties(quantapdf.native_path_commands PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;path-commands")
add_test(NAME quantapdf.native_scene_parity
  COMMAND quantapdf_native_public_render --scene-parity)
set_tests_properties(quantapdf.native_scene_parity PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-scene")
add_test(NAME quantapdf.native_composer_image
  COMMAND quantapdf_native_public_render --composer-image)
set_tests_properties(quantapdf.native_composer_image PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;composer;current-api")
add_test(NAME quantapdf.native_ordered_clip
  COMMAND quantapdf_native_public_render --ordered-clip)
set_tests_properties(quantapdf.native_ordered_clip PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-clip")
add_test(NAME quantapdf.native_deferred_clip
  COMMAND quantapdf_native_public_render --deferred-clip)
add_test(NAME quantapdf.native_deferred_clip_storage
  COMMAND quantapdf_native_public_render --deferred-clip-storage)
set_tests_properties(quantapdf.native_deferred_clip quantapdf.native_deferred_clip_storage PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-clip;text-path")
foreach(kind IN ITEMS clip-graphs clip-graphs-curves clip-graphs-storage clip-graphs-wide clip-originals integer-dpi-low integer-dpi-high fractional-text-page crop-text-page page-text-transform page-text-unit page-text-curves decimal-text-page decimal-literal image-affine-1 image-affine-2 image-affine-3 image-affine-4 fractional-dpi-page fractional-dpi-image fractional-dpi-boundaries fractional-dpi-curves)
  add_test(NAME quantapdf.native_${kind}
    COMMAND quantapdf_native_public_render --${kind})
  set_tests_properties(quantapdf.native_${kind} PROPERTIES
    TIMEOUT 45 LABELS "conformance;native;public-api;clip-graph")
endforeach()
add_test(NAME quantapdf.native_jpeg_images
  COMMAND quantapdf_native_public_render --jpeg-images)
set_tests_properties(quantapdf.native_jpeg_images PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;jpeg")
add_test(NAME quantapdf.native_image_interpolation
  COMMAND quantapdf_native_public_render --image-interpolation)
set_tests_properties(quantapdf.native_image_interpolation PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;image")
add_test(NAME quantapdf.native_image_depth
  COMMAND quantapdf_native_public_render --image-depth)
set_tests_properties(quantapdf.native_image_depth PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;image")
add_test(NAME quantapdf.native_ordered_scene
  COMMAND quantapdf_native_public_render --ordered-scene)
set_tests_properties(quantapdf.native_ordered_scene PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-scene")
add_test(NAME quantapdf.native_ordered_text
  COMMAND quantapdf_native_public_render --ordered-text)
set_tests_properties(quantapdf.native_ordered_text PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-text")
add_test(NAME quantapdf.native_ordered_paints
  COMMAND quantapdf_native_public_render --ordered-paints)
set_tests_properties(quantapdf.native_ordered_paints PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;ordered-paints")
add_test(NAME quantapdf.native_graphics_state
  COMMAND quantapdf_native_public_render --graphics-state)
set_tests_properties(quantapdf.native_graphics_state PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;graphics-state")
add_test(NAME quantapdf.native_form_xobjects
  COMMAND quantapdf_native_public_render --form-xobjects)
add_test(NAME quantapdf.native_inline_images
  COMMAND quantapdf_native_public_render --inline-images)
set_tests_properties(quantapdf.native_inline_images PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;image")
set_tests_properties(quantapdf.native_form_xobjects PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;public-api;form")
target_link_libraries(quantapdf_native_public_render PRIVATE
  QuantaPDF::QuantaPDF quantapdf_backend qpdf::libqpdf ZLIB::ZLIB)
if(MSVC)
  target_compile_options(quantapdf_native_public_render PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_public_render PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_public_render
  COMMAND quantapdf_native_public_render)
set_tests_properties(quantapdf.native_public_render PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api")

# Split the existing original Text, two-paint M2a and selected UserUnit
# public corpus into independent CTest invocations of the SAME executable.
# All originals, independent RGB goldens, faults and refusals still run;
# no new build target, workflow, installer or consumer, and no timeout raise.
# On CI #2318, the unsplit legacy public ASan test took 42.58/45 sec.
add_test(NAME quantapdf.native_public_ttf
  COMMAND quantapdf_native_public_render --public-ttf)
add_test(NAME quantapdf.native_affine_text
  COMMAND quantapdf_native_public_render --affine-text)
add_test(NAME quantapdf.native_text_modes
  COMMAND quantapdf_native_public_render --text-modes)
add_test(NAME quantapdf.native_cjk
  COMMAND quantapdf_native_public_render --cjk)
add_test(NAME quantapdf.native_usecmap
  COMMAND quantapdf_native_public_render --usecmap)
add_test(NAME quantapdf.native_gb1
  COMMAND quantapdf_native_public_render --gb1)
add_test(NAME quantapdf.native_cjk_collections
  COMMAND quantapdf_native_public_render --cjk-collections)
if(WIN32)
  target_link_libraries(quantapdf_native_public_render PRIVATE gdi32)
  add_test(NAME quantapdf.native_installed_cjk
    COMMAND quantapdf_native_public_render --installed-cjk)
  set_tests_properties(quantapdf.native_installed_cjk PROPERTIES
    TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;text")
endif()
add_test(NAME quantapdf.native_large_page
  COMMAND quantapdf_native_public_render --large-page)
set_tests_properties(quantapdf.native_large_page PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;text;geometry")
add_test(NAME quantapdf.native_winansi_ttf
  COMMAND quantapdf_native_public_render --winansi-ttf)
add_test(NAME quantapdf.native_symbol_ttf
  COMMAND quantapdf_native_public_render --symbol-ttf)
add_test(NAME quantapdf.native_glyph_names
  COMMAND quantapdf_native_public_render --glyph-names)
set_tests_properties(quantapdf.native_affine_text quantapdf.native_text_modes
  quantapdf.native_cjk quantapdf.native_winansi_ttf quantapdf.native_symbol_ttf
  quantapdf.native_glyph_names quantapdf.native_usecmap quantapdf.native_gb1
  quantapdf.native_cjk_collections PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;text")
add_test(NAME quantapdf.native_public_m2a
  COMMAND quantapdf_native_public_render --public-m2a)
add_test(NAME quantapdf.native_public_userunit7
  COMMAND quantapdf_native_public_render --public-userunit7)
set_tests_properties(
  quantapdf.native_public_ttf
  quantapdf.native_public_m2a
  quantapdf.native_public_userunit7 PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api")

# Independent M2b.1 original late-invalid PDF public Bitmap gate.
# Reuse this same existing native executable and real PDF/Context/Bitmap;
# do not add a consumer/installer target or extend historical timeouts.
add_test(NAME quantapdf.native_m2b1_public_negatives
  COMMAND quantapdf_native_public_render --m2b1-negatives)
set_tests_properties(quantapdf.native_m2b1_public_negatives PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;m2b1")

# Original FlateDecode XObject + embedded-TTF/Fill parity is its OWN
# independent full-image 72/96/144-DPI conformance gate. Reuse the
# exact same public native executable; avoid consuming the legacy
# 45s whole-corpus CTest budget. No extra target or CI workflow.
add_test(NAME quantapdf.native_m2b1_flate
  COMMAND quantapdf_native_public_render --m2b1-flate)
set_tests_properties(quantapdf.native_m2b1_flate PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;m2b1")

# Independent M2b.1 original RAW three-paint pixel references. The
# merged M1/M2a whole-corpus public CTest remains on its SAME 45-second
# ceiling; CI #2317 measured 44.02s/45s under Linux ASan contention.
# The 2 extra genuine PDF reference cases now have an isolated CTest
# invocation of the SAME existing public executable. No additional
# build target, no skipped reference, no timeout increase/probe CI.
add_test(NAME quantapdf.native_m2b1_raw
  COMMAND quantapdf_native_public_render --m2b1-raw)
set_tests_properties(quantapdf.native_m2b1_raw PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;m2b1")


# M2b.2d PUBLIC original-source W/W* root Text/Fill/Image in both orders.
# One already-built native executable, independent complete RGB 72/96/144 DPI
# and same-Context rejection/recovery. No consumer/installer target or probe CI.
# Keep the existing strict 45-second original rendering timeout unchanged.
add_test(NAME quantapdf.native_m2b2c_aligned
  COMMAND quantapdf_native_public_render --m2b2c-aligned)
set_tests_properties(quantapdf.native_m2b2c_aligned PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;m2b2c")

# TEST-ONLY Context OOM hook for the real Native V10 public Bitmap handoff.
# QPDF creates only the ORIGINAL source; no PDFium, second raster or SDK ABI.
# The independent installed C11 consumer remains public-header-only.
add_executable(quantapdf_native_userunit_oom test_native_userunit_oom.cpp)
target_compile_features(quantapdf_native_userunit_oom PRIVATE cxx_std_20)
target_include_directories(quantapdf_native_userunit_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(quantapdf_native_userunit_oom PRIVATE
  QUANTAPDF_TESTING=1)
target_link_libraries(quantapdf_native_userunit_oom PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_userunit_oom PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_userunit_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_userunit_oom
  COMMAND quantapdf_native_userunit_oom)
set_tests_properties(quantapdf.native_userunit_oom PROPERTIES
  TIMEOUT 30 LABELS "conformance;native;no-pdfium;oom;private-test-hook")


# Exact production C++ Source parser, independently compiled ONLY in
# this in-tree fault test. Its guarded stage probes are elided from
# the normal library and installed SDK. No PDFium or fallback.
# Keep this the SAME in-tree Source/OOM target, not an installed
# SDK/consumer project. Private C11 device/raster symbols are not
# public DLL exports, so exercise the real production implementation
# as test-linked objects, exactly like the existing native Clip tests.
add_executable(quantapdf_native_source_stage_oom
  test_native_source_stage_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/jpeg_validator.c"
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_image_stream.cpp"
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_source_text.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_source_stage_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1 QUANTAPDF_TESTING=1)
target_include_directories(quantapdf_native_source_stage_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_source_stage_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_source_stage_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_source_stage_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_source_stage_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_source_stage_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_source_stage_oom
  COMMAND quantapdf_native_source_stage_oom
  "${PROJECT_SOURCE_DIR}/tests/external_source_corpus/documents/yworks.clippath-cliprule-v1.pdf"
  "${PROJECT_SOURCE_DIR}/tests/external_source_corpus/documents/texample.intersecting-rings-v1.pdf")
set_tests_properties(quantapdf.native_source_stage_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;no-pdfium;source-staging;oom")

foreach(kind IN ITEMS fill clip)
  add_test(NAME quantapdf.native_fractional_${kind}_oom
    COMMAND quantapdf_native_source_stage_oom --fractional-${kind})
  set_tests_properties(quantapdf.native_fractional_${kind}_oom PROPERTIES
    TIMEOUT 40 LABELS "conformance;native;no-pdfium;source;fractional-path;oom")
endforeach()

add_test(NAME quantapdf.native_text_paths_oom
  COMMAND quantapdf_native_source_stage_oom --text-paths)
add_test(NAME quantapdf.native_text_path_state_oom
  COMMAND quantapdf_native_source_stage_oom --text-path-state)
set_tests_properties(quantapdf.native_text_paths_oom
  quantapdf.native_text_path_state_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;no-pdfium;source;text-path;oom")

add_test(NAME quantapdf.native_path_state_oom
  COMMAND quantapdf_native_source_stage_oom --path-state)
set_tests_properties(quantapdf.native_path_state_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;path-state;oom")
add_test(NAME quantapdf.native_clip_paths_oom
  COMMAND quantapdf_native_source_stage_oom --clip-paths)
set_tests_properties(quantapdf.native_clip_paths_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;clip-paths;oom")
add_test(NAME quantapdf.native_path_boundaries_oom
  COMMAND quantapdf_native_source_stage_oom --path-boundaries)
set_tests_properties(quantapdf.native_path_boundaries_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;coordinate-boundaries;oom")
add_test(NAME quantapdf.native_multi_contour_oom
  COMMAND quantapdf_native_source_stage_oom --multi-contour)
set_tests_properties(quantapdf.native_multi_contour_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;multi-contour;oom")
add_test(NAME quantapdf.native_path_commands_oom
  COMMAND quantapdf_native_source_stage_oom --path-commands)
set_tests_properties(quantapdf.native_path_commands_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;path-commands;oom")
add_test(NAME quantapdf.native_ordered_clip_oom
  COMMAND quantapdf_native_source_stage_oom --ordered-clip)
set_tests_properties(quantapdf.native_ordered_clip_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;ordered-clip")
add_test(NAME quantapdf.native_deferred_clip_oom
  COMMAND quantapdf_native_source_stage_oom --deferred-clip)
set_tests_properties(quantapdf.native_deferred_clip_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;ordered-clip;text-path;oom")
add_test(NAME quantapdf.native_clip_graphs_oom
  COMMAND quantapdf_native_source_stage_oom --clip-graphs)
set_tests_properties(quantapdf.native_clip_graphs_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;clip-graph;oom")
add_test(NAME quantapdf.native_clip_graphs_wide_oom
  COMMAND quantapdf_native_source_stage_oom --clip-graphs-wide)
set_tests_properties(quantapdf.native_clip_graphs_wide_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;clip-graph;oom")
add_test(NAME quantapdf.native_integer_dpi_oom
  COMMAND quantapdf_native_source_stage_oom --integer-dpi)
set_tests_properties(quantapdf.native_integer_dpi_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;integer-dpi;oom")
add_test(NAME quantapdf.native_fractional_text_page_oom
  COMMAND quantapdf_native_source_stage_oom --fractional-text-page)
set_tests_properties(quantapdf.native_fractional_text_page_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;fractional-page;oom")
add_test(NAME quantapdf.native_crop_text_page_oom
  COMMAND quantapdf_native_source_stage_oom --crop-text-page)
set_tests_properties(quantapdf.native_crop_text_page_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;crop-text;oom")
add_test(NAME quantapdf.native_page_text_transform_oom
  COMMAND quantapdf_native_source_stage_oom --page-text-transform)
set_tests_properties(quantapdf.native_page_text_transform_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;page-transform;text;oom")
add_test(NAME quantapdf.native_decimal_text_page_oom
  COMMAND quantapdf_native_source_stage_oom --decimal-text-page)
set_tests_properties(quantapdf.native_decimal_text_page_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;decimal-page;text;oom")
add_test(NAME quantapdf.native_image_affine_oom
  COMMAND quantapdf_native_source_stage_oom --image-affine)
set_tests_properties(quantapdf.native_image_affine_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;image-affine;oom")
add_test(NAME quantapdf.native_fractional_dpi_oom
  COMMAND quantapdf_native_source_stage_oom --fractional-dpi)
set_tests_properties(quantapdf.native_fractional_dpi_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;fractional-dpi;oom")
add_test(NAME quantapdf.native_jpeg_images_oom
  COMMAND quantapdf_native_source_stage_oom --jpeg-images)
set_tests_properties(quantapdf.native_jpeg_images_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;jpeg;oom")
add_test(NAME quantapdf.native_image_depth_oom
  COMMAND quantapdf_native_source_stage_oom --image-depth)
set_tests_properties(quantapdf.native_image_depth_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;image;oom")
add_test(NAME quantapdf.native_ordered_scene_oom
  COMMAND quantapdf_native_source_stage_oom --ordered-scene)
set_tests_properties(quantapdf.native_ordered_scene_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;ordered-scene")
add_test(NAME quantapdf.native_ordered_text_oom
  COMMAND quantapdf_native_source_stage_oom --ordered-text)
set_tests_properties(quantapdf.native_ordered_text_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;ordered-text;source-staging;oom")
add_test(NAME quantapdf.native_ordered_paints_oom
  COMMAND quantapdf_native_source_stage_oom --ordered-paints)
set_tests_properties(quantapdf.native_ordered_paints_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;ordered-paints;source-staging;oom")
add_test(NAME quantapdf.native_graphics_state_oom
  COMMAND quantapdf_native_source_stage_oom --graphics-state)
set_tests_properties(quantapdf.native_graphics_state_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;graphics-state;source-staging;oom")
add_test(NAME quantapdf.native_form_xobjects_oom
  COMMAND quantapdf_native_source_stage_oom --form-xobjects)
add_test(NAME quantapdf.native_inline_images_oom
  COMMAND quantapdf_native_source_stage_oom --inline-images)
set_tests_properties(quantapdf.native_inline_images_oom PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;oom;image")
add_test(NAME quantapdf.native_text_modes_oom
  COMMAND quantapdf_native_source_stage_oom --text-modes)
add_test(NAME quantapdf.native_cjk_oom
  COMMAND quantapdf_native_source_stage_oom --cjk)
set_tests_properties(quantapdf.native_text_modes_oom quantapdf.native_cjk_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;text;source-staging;oom")
set_tests_properties(quantapdf.native_form_xobjects_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;form;source-staging;oom")

add_test(NAME quantapdf.native_content_stream_oom
  COMMAND quantapdf_native_source_stage_oom --content-streams)
set_tests_properties(quantapdf.native_content_stream_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;source-staging;content-streams;oom")

# M2a true Source/IR/compiled C11 recovery and N/N-1 faults live in the
# SAME existing native Source/OOM executable, with no extra target, provider,
# installer/consumer project or CI workflow. Preserve both exhaustive
# fault suites and each historical 40-second CTest timeout; the merged
# master #2307 ASan failure was their combined 40.06-second invocation.
add_test(NAME quantapdf.native_source_m2a_oom
  COMMAND quantapdf_native_source_stage_oom --m2a)
set_tests_properties(quantapdf.native_source_m2a_oom PROPERTIES
  TIMEOUT 40 LABELS "conformance;native;no-pdfium;source-staging;oom;m2a")

# PDF 'n' discards the current path without adding paint or changing Clip.
# Authored qpdf documents exercise the current Source and single C11 raster.
add_executable(quantapdf_native_unpainted_n
  test_native_unpainted_n.cpp)
target_compile_features(quantapdf_native_unpainted_n PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_unpainted_n PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_unpainted_n PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_unpainted_n PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_unpainted_n
  COMMAND quantapdf_native_unpainted_n)
set_tests_properties(quantapdf.native_unpainted_n PROPERTIES
  TIMEOUT 35 LABELS "conformance;native;no-pdfium;public-api;path")

# Original PDF re signed dimensions; immutable Source m/l/l/l/h winding
# and one pure-C11 V5 raster. No PDFium and no source provider fallback.
add_executable(quantapdf_native_signed_re test_native_signed_re.cpp)
target_compile_features(quantapdf_native_signed_re PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_signed_re PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_signed_re PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_signed_re PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_signed_re COMMAND quantapdf_native_signed_re)
set_tests_properties(quantapdf.native_signed_re PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;path")

# Strict stroking-only w/J/j source graphics state on public V10 Fill/
# RAW Image pages: no invisible Stroke painter, PDFium or second raster.
add_executable(quantapdf_native_stroke_state test_native_stroke_state.cpp)
target_compile_features(quantapdf_native_stroke_state PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_stroke_state PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_stroke_state PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_stroke_state PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_stroke_state
  COMMAND quantapdf_native_stroke_state)
set_tests_properties(quantapdf.native_stroke_state PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;graphics-state")

# Strict original PDF M/d (stroke-only) metadata on public Native V10
# Fill/RAW Image pages; no stroke producer or fallback.
add_executable(quantapdf_native_miter_dash test_native_miter_dash.cpp)
target_compile_features(quantapdf_native_miter_dash PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_miter_dash PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_miter_dash PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_miter_dash PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_miter_dash COMMAND quantapdf_native_miter_dash)
set_tests_properties(quantapdf.native_miter_dash PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;graphics-state")

# Public Source V10 stroking-only DeviceGray/RGB/CMYK state.
# One source producer, one C11 raster, no fallback or PDFium.
add_executable(quantapdf_native_stroke_color test_native_stroke_color.cpp)
target_compile_features(quantapdf_native_stroke_color PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_stroke_color PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_stroke_color PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_stroke_color PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_stroke_color COMMAND quantapdf_native_stroke_color)
set_tests_properties(quantapdf.native_stroke_color PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;graphics-state")

# Integration of six independent Native V10 grammar changes: original
# QPDF-authored cross-feature positive and atomic refusal, no second raster.
add_executable(quantapdf_native_integrated_v10 test_native_integrated_v10.cpp)
target_compile_features(quantapdf_native_integrated_v10 PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_integrated_v10 PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_integrated_v10 PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_integrated_v10 PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_integrated_v10 COMMAND quantapdf_native_integrated_v10)
set_tests_properties(quantapdf.native_integrated_v10 PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;integration")

# Public native Source V10 authored cubic Bezier c -> owned Composer IR
# -> the pre-existing pure-C11 bounded cubic Fill flattener (no PDFium).
add_executable(quantapdf_native_cubic_fill test_native_cubic_fill.cpp)
target_compile_features(quantapdf_native_cubic_fill PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_cubic_fill PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_cubic_fill PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_cubic_fill PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_cubic_fill COMMAND quantapdf_native_cubic_fill)
set_tests_properties(quantapdf.native_cubic_fill PROPERTIES
  TIMEOUT 45 LABELS "conformance;native;no-pdfium;public-api;cubic-fill")

# Stacked Source V10 native authored cubic c/v/y one-W/W* Clip
# geometry via the SAME C11 V5 raster; no PDFium/alternate pixel path.
add_executable(quantapdf_native_curved_clip test_native_curved_clip.cpp)
target_compile_features(quantapdf_native_curved_clip PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_curved_clip PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_curved_clip PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_curved_clip PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_curved_clip COMMAND quantapdf_native_curved_clip)
set_tests_properties(quantapdf.native_curved_clip PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;curved-clip")

# Private C11 V5 two-owned-Clip Image/PATH conformance. Source V10
# selects this same raster after publishing its bounded owned graph.
quantapdf_native_test(quantapdf_native_two_owned_clip_v5
  native/test_native_two_owned_clip_v5.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Private two-owned-Clip true-DPI projection into the same V5 raster.
# The public Source fixtures below qualify the original-PDF producer.
quantapdf_native_test(quantapdf_native_two_clip_device
  native/test_native_two_clip_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
# Original PDF two-leaf Clip ownership through the public render API.
add_executable(quantapdf_native_two_curved_source test_native_two_curved_source.cpp)
target_compile_features(quantapdf_native_two_curved_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_two_curved_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_two_curved_source PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_two_curved_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_two_curved_source
  COMMAND quantapdf_native_two_curved_source)
set_tests_properties(quantapdf.native_two_curved_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;two-clip")

# Exact Source materializer with test-only returning-NULL allocation faults.
add_executable(quantapdf_native_two_clip_source_oom
  test_native_two_clip_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_two_clip_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_two_clip_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_two_clip_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_two_clip_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_two_clip_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_two_clip_source_oom PRIVATE /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_two_clip_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_two_clip_source_oom
  COMMAND quantapdf_native_two_clip_source_oom)
set_tests_properties(quantapdf.native_two_clip_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;two-clip;oom")

# Explicit PATH-only Clip projection reuses the canonical bounded C11
# sampler while preserving older device and V5 admission contracts.
quantapdf_native_test(quantapdf_native_clipped_path_device
  native/test_native_clipped_path_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Original PDFs containing only bounded opaque PATH fills under Clip.
add_executable(quantapdf_native_clipped_path_source
  test_native_clipped_path_source.cpp)
target_compile_features(quantapdf_native_clipped_path_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_clipped_path_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_clipped_path_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_clipped_path_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_clipped_path_source
  COMMAND quantapdf_native_clipped_path_source)
set_tests_properties(quantapdf.native_clipped_path_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;clipped-path")

# Exercise the actual Source owner at every PATH/GS/Clip C allocation.
add_executable(quantapdf_native_clipped_path_source_oom
  test_native_clipped_path_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_clipped_path_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_clipped_path_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_clipped_path_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_clipped_path_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_clipped_path_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_clipped_path_source_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_clipped_path_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_clipped_path_source_oom
  COMMAND quantapdf_native_clipped_path_source_oom)
set_tests_properties(quantapdf.native_clipped_path_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;clipped-path;oom")

# Original bounded LINE/CUBIC/empty Clip pairs with the same C11 sampler.
add_executable(quantapdf_native_bounded_clip_pairs
  test_native_bounded_clip_pairs.cpp)
target_compile_features(quantapdf_native_bounded_clip_pairs PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_bounded_clip_pairs PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_bounded_clip_pairs PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_bounded_clip_pairs PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_bounded_clip_pairs
  COMMAND quantapdf_native_bounded_clip_pairs)
set_tests_properties(quantapdf.native_bounded_clip_pairs PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;two-clip")

# Exact original Source ownership and rollback for line/empty Clip pairs.
add_executable(quantapdf_native_bounded_clip_pairs_oom
  test_native_bounded_clip_pairs_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_bounded_clip_pairs_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_bounded_clip_pairs_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_bounded_clip_pairs_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_bounded_clip_pairs_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_bounded_clip_pairs_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_bounded_clip_pairs_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_bounded_clip_pairs_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_bounded_clip_pairs_oom
  COMMAND quantapdf_native_bounded_clip_pairs_oom)
set_tests_properties(quantapdf.native_bounded_clip_pairs_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;two-clip;oom")

# Two distinct frozen Clip states use the same bounded C11 compositor.
quantapdf_native_test(quantapdf_native_clip_states_device
  native/test_native_clip_states_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Original q/Q restores the first Clip independently of its intersection.
add_executable(quantapdf_native_clip_states_source
  test_native_clip_states_source.cpp)
target_compile_features(quantapdf_native_clip_states_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_clip_states_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_clip_states_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_clip_states_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_clip_states_source
  COMMAND quantapdf_native_clip_states_source)
set_tests_properties(quantapdf.native_clip_states_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;clip-states")

# Exact Source owners, two-GS identity and allocation rollback.
add_executable(quantapdf_native_clip_states_source_oom
  test_native_clip_states_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_clip_states_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_clip_states_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_clip_states_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_clip_states_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_clip_states_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_clip_states_source_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_clip_states_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_clip_states_source_oom
  COMMAND quantapdf_native_clip_states_source_oom)
set_tests_properties(quantapdf.native_clip_states_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;clip-states;oom")

# Compound Clip winding stays inside the same bounded C11 sampler.
quantapdf_native_test(quantapdf_native_compound_clip_device
  native/test_native_compound_clip_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Original two-contour W/W* paths, holes and q/Q restoration.
add_executable(quantapdf_native_compound_clip_source
  test_native_compound_clip_source.cpp)
target_compile_features(quantapdf_native_compound_clip_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_compound_clip_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_compound_clip_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_compound_clip_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_compound_clip_source
  COMMAND quantapdf_native_compound_clip_source)
set_tests_properties(quantapdf.native_compound_clip_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;compound-clip")

# Exact compound Clip owners and complete allocation rollback.
add_executable(quantapdf_native_compound_clip_source_oom
  test_native_compound_clip_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_compound_clip_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_compound_clip_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_compound_clip_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_compound_clip_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_compound_clip_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_compound_clip_source_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_compound_clip_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_compound_clip_source_oom
  COMMAND quantapdf_native_compound_clip_source_oom)
set_tests_properties(quantapdf.native_compound_clip_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;compound-clip;oom")

quantapdf_native_test(quantapdf_native_unclipped_prefix_device
  native/test_native_unclipped_prefix_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Original GS0 paint prefixes before one/two bounded W/W* scopes.
add_executable(quantapdf_native_unclipped_prefix_source
  test_native_unclipped_prefix_source.cpp)
target_compile_features(quantapdf_native_unclipped_prefix_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_unclipped_prefix_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_unclipped_prefix_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_unclipped_prefix_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_unclipped_prefix_source
  COMMAND quantapdf_native_unclipped_prefix_source)
set_tests_properties(quantapdf.native_unclipped_prefix_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;unclipped-prefix")

# Exact prefix ownership, frozen memberships and allocation rollback.
add_executable(quantapdf_native_unclipped_prefix_source_oom
  test_native_unclipped_prefix_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_unclipped_prefix_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_unclipped_prefix_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_unclipped_prefix_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_unclipped_prefix_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_unclipped_prefix_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_unclipped_prefix_source_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_unclipped_prefix_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_unclipped_prefix_source_oom
  COMMAND quantapdf_native_unclipped_prefix_source_oom)
set_tests_properties(quantapdf.native_unclipped_prefix_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;unclipped-prefix;oom")

quantapdf_native_test(quantapdf_native_sibling_clip_device
  native/test_native_sibling_clip_device.c
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Two independently owned Clip scopes separated by original Q restoration.
add_executable(quantapdf_native_sibling_clip_source
  test_native_sibling_clip_source.cpp)
target_compile_features(quantapdf_native_sibling_clip_source PRIVATE cxx_std_20)
target_link_libraries(quantapdf_native_sibling_clip_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_sibling_clip_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_sibling_clip_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_sibling_clip_source
  COMMAND quantapdf_native_sibling_clip_source)
set_tests_properties(quantapdf.native_sibling_clip_source PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;public-api;sibling-clip")

# Production Source owner failure injection and detached sibling identities.
add_executable(quantapdf_native_sibling_clip_source_oom
  test_native_sibling_clip_source_oom.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_ir_v1.c"
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_compile_definitions(quantapdf_native_sibling_clip_source_oom PRIVATE
  QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST=1)
target_include_directories(quantapdf_native_sibling_clip_source_oom PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_sibling_clip_source_oom PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_sibling_clip_source_oom PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(UNIX)
  target_link_libraries(quantapdf_native_sibling_clip_source_oom PRIVATE m)
endif()
if(MSVC)
  target_compile_options(quantapdf_native_sibling_clip_source_oom PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_sibling_clip_source_oom PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_sibling_clip_source_oom
  COMMAND quantapdf_native_sibling_clip_source_oom)
set_tests_properties(quantapdf.native_sibling_clip_source_oom PROPERTIES
  TIMEOUT 60 LABELS "conformance;native;no-pdfium;source;sibling-clip;oom")

# One original multi-page PDF: sibling/empty/disjoint/blank Clip state never
# leaks across sequential page loads, refusals, or split /Contents streams.
add_executable(quantapdf_native_clip_page_isolation_source
  test_native_clip_page_isolation_source.cpp)
target_compile_features(quantapdf_native_clip_page_isolation_source PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_clip_page_isolation_source PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_clip_page_isolation_source PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_clip_page_isolation_source PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_clip_page_isolation_source
  COMMAND quantapdf_native_clip_page_isolation_source)
set_tests_properties(quantapdf.native_clip_page_isolation_source PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;public-api;clip-page-isolation")

# One 12-page original PDF: nearest inherited/local /Resources resolution,
# shared indirect XObjects and exact fail-closed missing/invalid references.
add_executable(quantapdf_native_source_resource_ancestry
  test_native_source_resource_ancestry.cpp)
target_compile_features(quantapdf_native_source_resource_ancestry PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_source_resource_ancestry PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_source_resource_ancestry PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_source_resource_ancestry PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_source_resource_ancestry
  COMMAND quantapdf_native_source_resource_ancestry)
set_tests_properties(quantapdf.native_source_resource_ancestry PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;public-api;resources;page-tree")

# One 20-page original: inherited/local quarter-boxes, negative origins,
# fractional CropBoxes, strict malformed geometry and surviving bitmaps.
add_executable(quantapdf_native_page_geometry_ancestry
  test_native_page_geometry_ancestry.cpp)
target_compile_features(quantapdf_native_page_geometry_ancestry PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_page_geometry_ancestry PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_page_geometry_ancestry PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_page_geometry_ancestry PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_page_geometry_ancestry
  COMMAND quantapdf_native_page_geometry_ancestry)
set_tests_properties(quantapdf.native_page_geometry_ancestry PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;public-api;page-tree;geometry")

# Validate complete original Source V10 PageTree traversal, not a
# PDF-writer-corrected graph. Public facade must also fail closed.
add_executable(quantapdf_native_source_pagetree_contract
  test_native_source_pagetree_contract.cpp
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c")
target_include_directories(quantapdf_native_source_pagetree_contract PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_source_pagetree_contract PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_source_pagetree_contract PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_source_pagetree_contract PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_source_pagetree_contract PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_source_pagetree_contract
  COMMAND quantapdf_native_source_pagetree_contract)
set_tests_properties(quantapdf.native_source_pagetree_contract PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;source;public-api;page-tree")

# Deterministic generated original-PDF corpus, distinct from the external
# provenance/licensing corpus and the historical PDFium source oracles.
# A Python integrity gate SHA-256 qualifies bytes before ANY native render.
# Separate C++ public-ABI execution and strict receipt reconciliation
# prove cross-document isolation in three seeded orders at three DPIs.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(_native_v10_corpus_script
  "${PROJECT_SOURCE_DIR}/tools/qualification/native_v10_corpus.py")
set(_native_v10_corpus_manifest
  "${PROJECT_SOURCE_DIR}/tests/native/corpus_v10_manifest.json")
set(_native_v10_corpus_assets
  "${CMAKE_CURRENT_BINARY_DIR}/native-v10-cross-document-assets")
set(_native_v10_corpus_receipt
  "${CMAKE_CURRENT_BINARY_DIR}/native-v10-cross-document-receipt.json")

add_test(NAME quantapdf.native_v10_corpus_integrity
  COMMAND "${Python3_EXECUTABLE}" "${_native_v10_corpus_script}"
    --mode prepare
    --manifest "${_native_v10_corpus_manifest}"
    --assets "${_native_v10_corpus_assets}"
    --report "${_native_v10_corpus_receipt}")
set_tests_properties(quantapdf.native_v10_corpus_integrity PROPERTIES
  TIMEOUT 20
  LABELS "conformance;native;no-pdfium;source;corpus;sha256"
  FIXTURES_SETUP native_v10_corpus_prepared)

add_executable(quantapdf_native_v10_corpus_replay
  test_native_v10_corpus_replay.cpp)
target_compile_features(quantapdf_native_v10_corpus_replay PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_v10_corpus_replay PRIVATE
  QuantaPDF::QuantaPDF)
if(MSVC)
  target_compile_options(quantapdf_native_v10_corpus_replay PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_corpus_replay PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_corpus_replay
  COMMAND quantapdf_native_v10_corpus_replay
    "${_native_v10_corpus_assets}" "${_native_v10_corpus_receipt}")
set_tests_properties(quantapdf.native_v10_corpus_replay PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;public-api;corpus;replay"
  FIXTURES_REQUIRED native_v10_corpus_prepared
  FIXTURES_SETUP native_v10_corpus_replayed)

add_test(NAME quantapdf.native_v10_corpus_reconcile
  COMMAND "${Python3_EXECUTABLE}" "${_native_v10_corpus_script}"
    --mode reconcile
    --manifest "${_native_v10_corpus_manifest}"
    --assets "${_native_v10_corpus_assets}"
    --report "${_native_v10_corpus_receipt}")
set_tests_properties(quantapdf.native_v10_corpus_reconcile PROPERTIES
  TIMEOUT 20
  LABELS "conformance;native;no-pdfium;source;corpus;reconcile"
  FIXTURES_REQUIRED native_v10_corpus_replayed)

# External original-PDF Native V10 conformance is strictly separate from
# both the historical PDFium oracles and the generated 12-document corpus.
# First verify ALL seven already provenance-reviewed originals and SHA-256
# through the existing external admission verifier (native pass count=0).
# Only then may the public C11 renderer qualify the three explicit V10
# page/status cases; recheck originals and reconcile actual execution.
set(_native_ext_v10_manifest
  "${PROJECT_SOURCE_DIR}/tests/external_source_corpus/manifest.json")
set(_native_ext_v10_assets
  "${PROJECT_SOURCE_DIR}/tests/external_source_corpus/documents")
set(_native_ext_v10_integrity
  "${CMAKE_CURRENT_BINARY_DIR}/native-v10-external-integrity.json")
set(_native_ext_v10_receipt
  "${CMAKE_CURRENT_BINARY_DIR}/native-v10-external-replay.json")
set(_native_ext_v10_checker
  "${PROJECT_SOURCE_DIR}/tools/qualification/native_v10_external_reconcile.py")

add_test(NAME quantapdf.native_v10_external_integrity
  COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tools/qualification/external_pdf_corpus.py"
    --manifest "${_native_ext_v10_manifest}"
    --assets "${_native_ext_v10_assets}"
    --report "${_native_ext_v10_integrity}")
set_tests_properties(quantapdf.native_v10_external_integrity PROPERTIES
  TIMEOUT 30
  LABELS "conformance;native;no-pdfium;external;sha256;provenance"
  FIXTURES_SETUP native_v10_external_verified)

add_executable(quantapdf_native_v10_external_replay
  test_native_v10_external_replay.cpp)
target_compile_features(quantapdf_native_v10_external_replay PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_v10_external_replay PRIVATE
  QuantaPDF::QuantaPDF)
if(MSVC)
  target_compile_options(quantapdf_native_v10_external_replay PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_external_replay PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_external_replay
  COMMAND quantapdf_native_v10_external_replay
    "${_native_ext_v10_assets}" "${_native_ext_v10_receipt}")
set_tests_properties(quantapdf.native_v10_external_replay PROPERTIES
  TIMEOUT 40
  LABELS "conformance;native;no-pdfium;external;public-api;replay"
  FIXTURES_REQUIRED native_v10_external_verified
  FIXTURES_SETUP native_v10_external_replayed)

add_test(NAME quantapdf.native_v10_external_reconcile
  COMMAND "${Python3_EXECUTABLE}" "${_native_ext_v10_checker}"
    --manifest "${_native_ext_v10_manifest}"
    --assets "${_native_ext_v10_assets}"
    --integrity "${_native_ext_v10_integrity}"
    --receipt "${_native_ext_v10_receipt}")
set_tests_properties(quantapdf.native_v10_external_reconcile PROPERTIES
  TIMEOUT 30
  LABELS "conformance;native;no-pdfium;external;reconcile"
  FIXTURES_REQUIRED native_v10_external_replayed)

# Additional independently sourced complex original PDF outcomes:
# unchanged yWorks has now qualified exact public 72-DPI Native C11 RGB,
# TeXample remains strictly UNSUPPORTED/null Bitmap. Reuse the full
# seven-source SHA/license verifier without modifying any original.
# Every original is independently reopened, followed by the reviewed
# white blank recovery; both yWorks and blank Bitmap owners outlive
# their Documents, Page leases and the shared Context.
set(_native_ext_v10_remaining_receipt
  "${CMAKE_CURRENT_BINARY_DIR}/native-v10-external-remaining-replay.json")

add_executable(quantapdf_native_v10_external_remaining
  test_native_v10_external_remaining.cpp)
target_compile_features(quantapdf_native_v10_external_remaining PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_v10_external_remaining PRIVATE
  QuantaPDF::QuantaPDF)
if(MSVC)
  target_compile_options(quantapdf_native_v10_external_remaining PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_external_remaining PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_external_remaining
  COMMAND quantapdf_native_v10_external_remaining
    "${_native_ext_v10_assets}" "${_native_ext_v10_remaining_receipt}")
set_tests_properties(quantapdf.native_v10_external_remaining PROPERTIES
  TIMEOUT 60
  LABELS "conformance;native;no-pdfium;external;public-api;wstar;rgb;refusal"
  FIXTURES_REQUIRED native_v10_external_verified
  FIXTURES_SETUP native_v10_external_remaining_replayed)

add_test(NAME quantapdf.native_v10_external_remaining_reconcile
  COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tools/qualification/native_v10_external_remaining.py"
    --manifest "${_native_ext_v10_manifest}"
    --assets "${_native_ext_v10_assets}"
    --integrity "${_native_ext_v10_integrity}"
    --receipt "${_native_ext_v10_remaining_receipt}")
set_tests_properties(
  quantapdf.native_v10_external_remaining_reconcile PROPERTIES
  TIMEOUT 30
  LABELS "conformance;native;no-pdfium;external;rgb;status;reconcile"
  FIXTURES_REQUIRED native_v10_external_remaining_replayed)

# The reviewed ORIGINAL PDFium/Cairo 923-byte black PATH is the first
# external opaque gs and isolated DeviceRGB Page Group native-positive.
# This target links the existing public C11 API and QPDF TEST-ONLY input
# author; no PDFium reference pixels, second raster or SDK ABI expansion.
add_executable(quantapdf_native_v10_opaque_gs
  test_native_v10_opaque_gs.cpp
  "${PROJECT_SOURCE_DIR}/src/backend/qpdf_page_ir.cpp"
  "${PROJECT_SOURCE_DIR}/src/ir/ir.c"
  "${PROJECT_SOURCE_DIR}/src/resource/resource_registry.c")
target_include_directories(quantapdf_native_v10_opaque_gs PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_v10_opaque_gs PRIVATE
  c_std_11 cxx_std_20)
target_link_libraries(quantapdf_native_v10_opaque_gs PRIVATE
  quantapdf_backend QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_v10_opaque_gs PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_opaque_gs PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_opaque_gs
  COMMAND quantapdf_native_v10_opaque_gs
    "${_native_ext_v10_assets}")
set_tests_properties(quantapdf.native_v10_opaque_gs PROPERTIES
  TIMEOUT 75
  LABELS "conformance;native;no-pdfium;public-api;external;opaque;gs;group"
  FIXTURES_REQUIRED native_v10_external_verified)

# Existing pure C11 raster: prove exact full-device rectangle topology
# before using one conservative sample test instead of four redundant
# winding-edge tests; same 8m work limit and fail-closed partial shapes.
quantapdf_native_test(quantapdf_native_full_canvas_rect_budget
  native/test_native_full_canvas_rect_budget.c
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# First unchanged externally sourced original W/n Clip + width-1
# closed triangle Stroke under PUBLIC Source V10. QPDF is linked only
# for TEST-ONLY authored negative PDFs; production has one C11 raster.
add_executable(quantapdf_native_v10_external_clip_stroke
  test_native_v10_external_clip_stroke.cpp)
target_compile_features(quantapdf_native_v10_external_clip_stroke PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_v10_external_clip_stroke PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_v10_external_clip_stroke PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_external_clip_stroke PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_external_clip_stroke
  COMMAND quantapdf_native_v10_external_clip_stroke
    "${_native_ext_v10_assets}")
set_tests_properties(quantapdf.native_v10_external_clip_stroke PROPERTIES
  TIMEOUT 70
  LABELS "conformance;native;no-pdfium;external;public-api;clipped-stroke"
  FIXTURES_REQUIRED native_v10_external_verified)

# One W/W* Clip leaf with two original closed contours under the same
# frozen GS, bounded to nine source commands. This test authors only
# ORIGINAL INPUT PDFs; the existing public Native C11 renderer alone
# produces RGB and proves the even-odd hole/nonzero center difference.
add_executable(quantapdf_native_v10_wstar_compound
  test_native_v10_wstar_compound.cpp)
target_compile_features(quantapdf_native_v10_wstar_compound PRIVATE
  cxx_std_20)
target_link_libraries(quantapdf_native_v10_wstar_compound PRIVATE
  QuantaPDF::QuantaPDF qpdf::libqpdf)
if(MSVC)
  target_compile_options(quantapdf_native_v10_wstar_compound PRIVATE
    /W4 /WX /utf-8)
else()
  target_compile_options(quantapdf_native_v10_wstar_compound PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.native_v10_wstar_compound
  COMMAND quantapdf_native_v10_wstar_compound)
set_tests_properties(quantapdf.native_v10_wstar_compound PROPERTIES
  TIMEOUT 70
  LABELS "conformance;native;no-pdfium;public-api;wstar;two-contour;strict")

# One fully admitted clipped C11 Fill on a 600x600 page: prove the
# actual draw/Clip edge bounding intersection pays every visited
# 4x4 sample and rejects at one below the SAME original work budget.
# No PDFium, qpdf output, raster fallback or second sampler.
quantapdf_native_test(quantapdf_native_clipped_region_budget
  native/test_native_clipped_region_budget.c
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Exact PRIVATE V10 two-GS (leaf1 then frozen intersection) visible-work
# lease on a 600x600 C11 source page. Two independent opaque Fill layers
# each receive <= half of the unchanged sample cap; the old two-GS
# wrapper MUST still refuse the identical full-page-cost fixture.
quantapdf_native_test(quantapdf_native_two_gs_visible_budget
  native/test_native_two_gs_visible_budget.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Exact private 3-GS / seven-Clip / three-Fill C11 acceptance.
# Reuse the existing standalone native test runner; no new consumer
# or installer project is introduced.
quantapdf_native_test(quantapdf_native_three_gs_visible_budget
  native/test_native_three_gs_visible_budget.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Private 3-GS branch q/Q proof: four frozen Clip leaves, three independent
# intersections (5={1,2}; 6={1,3}; 7={1,4}), no Source ABI change.
quantapdf_native_test(quantapdf_native_three_gs_branch_budget
  native/test_native_three_gs_branch_budget.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# PRIVATE exact Stroke-first 3GS original-like branch proof.
# Existing native C11 runner only; no installer, consumer or extra CI.
quantapdf_native_test(quantapdf_native_three_gs_branch_stroke_work
  native/test_native_three_gs_branch_stroke_work.c
  $<TARGET_OBJECTS:quantapdf_native_raster_objects>
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")

# Private production-C11 two curved-Clip subpixel acceptance (#528).
# Compile the SAME shipped C11 sampler, no alternate painter/QPDF/PDFium.
add_executable(quantapdf_native_two_curved_clip_c11
  test_native_two_curved_clip_c11.c
  ${quantapdf_scene_sources}
  "${PROJECT_SOURCE_DIR}/src/render/ir_raster.c"
  "${PROJECT_SOURCE_DIR}/src/render/native_device_plan.c")
target_include_directories(quantapdf_native_two_curved_clip_c11 PRIVATE
  "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/include")
target_compile_features(quantapdf_native_two_curved_clip_c11 PRIVATE c_std_11)
if(MSVC)
  target_compile_options(quantapdf_native_two_curved_clip_c11 PRIVATE /W4 /WX)
else()
  target_compile_options(quantapdf_native_two_curved_clip_c11 PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
if(UNIX)
  target_link_libraries(quantapdf_native_two_curved_clip_c11 PRIVATE m)
endif()
add_test(NAME quantapdf.native_two_curved_clip_c11
  COMMAND quantapdf_native_two_curved_clip_c11)
set_tests_properties(quantapdf.native_two_curved_clip_c11 PROPERTIES
  TIMEOUT 30 LABELS "conformance;native;no-pdfium;c11;curved-clip;ownership")

# Existing annotation mutation executable, now in native runtime acceptance.
# Per-session fault hooks are private; no PDFium or installer/consumer project.
add_executable(quantapdf_test_pdf_annotation_mutation
  "${PROJECT_SOURCE_DIR}/tests/test_pdf_annotation_mutation.c"
  "${PROJECT_SOURCE_DIR}/tests/pdf_edit_fault_hook.c")
target_compile_features(quantapdf_test_pdf_annotation_mutation PRIVATE c_std_11)
target_link_libraries(quantapdf_test_pdf_annotation_mutation PRIVATE QuantaPDF::QuantaPDF)
target_compile_definitions(quantapdf_test_pdf_annotation_mutation PRIVATE
  QUANTAPDF_TESTING=1
  MUTATION_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotation-mutation.pdf"
  NO_ANNOTS_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/one-page.pdf"
  NONARRAY_ANNOTS_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotations-nonarray.pdf"
  SIGNED_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotation-mutation-signed.pdf"
  UNSIGNED_SIGNATURE_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotation-mutation-unsigned-signature.pdf"
  JS_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotation-mutation-js.pdf"
  LATE_MALFORMED_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/annotations-late-malformed.pdf"
  ENCRYPTED_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/encrypted-one-page.pdf"
  NON_PDF="${PROJECT_SOURCE_DIR}/tests/fixtures/composition-non-pdf.txt"
  OUTPUT_A_PDF="${CMAKE_CURRENT_BINARY_DIR}/annotation-mutation-a.pdf"
  OUTPUT_B_PDF="${CMAKE_CURRENT_BINARY_DIR}/annotation-mutation-b.pdf"
  OUTPUT_JS_PDF="${CMAKE_CURRENT_BINARY_DIR}/annotation-mutation-js.pdf")
if(MSVC)
  target_compile_options(quantapdf_test_pdf_annotation_mutation PRIVATE /W4 /WX)
else()
  target_compile_options(quantapdf_test_pdf_annotation_mutation PRIVATE
    -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME quantapdf.pdf_annotation_transaction
  COMMAND quantapdf_test_pdf_annotation_mutation transaction)
set_tests_properties(quantapdf.pdf_annotation_transaction PROPERTIES
  TIMEOUT 60 LABELS "native;no-pdfium;transactions;oom")
