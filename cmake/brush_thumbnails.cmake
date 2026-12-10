# Built-in brush thumbnails are rendered at build time and shipped as one
# resource pack, so no launch renders them (src/ui/windows/brush_thumbnail_store.hpp).
add_executable(vecto-brush-thumbnails tools/brush_thumbnails/generate.cpp)
target_include_directories(vecto-brush-thumbnails PRIVATE include src)
target_compile_features(vecto-brush-thumbnails PRIVATE cxx_std_20)
target_link_libraries(vecto-brush-thumbnails PRIVATE vecto::application vecto_qt_boundary Qt6::Widgets)
set_property(TARGET vecto-brush-thumbnails PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
if(MSVC)
  target_compile_options(vecto-brush-thumbnails PRIVATE /EHsc)
endif()
set(VECTO_BRUSH_THUMBNAIL_DIR "${CMAKE_CURRENT_BINARY_DIR}/brush-thumbnails")
set(VECTO_BRUSH_THUMBNAIL_PACK "${VECTO_BRUSH_THUMBNAIL_DIR}/brush-thumbnails.pack")
# Windows has no rpath: the generator finds the shared Qt DLLs through PATH.
set(_vecto_brush_thumbnail_runner)
if(WIN32)
  set(_vecto_brush_thumbnail_runner
    "${CMAKE_COMMAND}" -E env --modify "PATH=path_list_prepend:${VECTO_QT_ROOT}/bin" --)
endif()
add_custom_command(OUTPUT "${VECTO_BRUSH_THUMBNAIL_PACK}"
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${VECTO_BRUSH_THUMBNAIL_DIR}"
  COMMAND ${_vecto_brush_thumbnail_runner} $<TARGET_FILE:vecto-brush-thumbnails> "${VECTO_BRUSH_THUMBNAIL_PACK}"
  DEPENDS vecto-brush-thumbnails
  COMMENT "Rendering built-in brush thumbnails"
  VERBATIM)

function(vecto_add_brush_thumbnails target)
  qt_add_resources(${target} vecto_brush_thumbnails
    PREFIX "/brush-thumbnails" BASE "${VECTO_BRUSH_THUMBNAIL_DIR}"
    OPTIONS --no-compress
    FILES "${VECTO_BRUSH_THUMBNAIL_PACK}")
endfunction()
