if(WIN32)
  set(_svg_rust_library "${CMAKE_BINARY_DIR}/cargo/${VECTO_RUST_TARGET_TRIPLE}/release/vecto_svg_bridge.lib")
else()
  set(_svg_rust_library "${CMAKE_BINARY_DIR}/cargo/${VECTO_RUST_TARGET_TRIPLE}/release/libvecto_svg_bridge.a")
endif()
add_custom_command(OUTPUT "${_svg_rust_library}"
  COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/build_text_bridge.py"
    --root "${CMAKE_SOURCE_DIR}" --target-dir "${CMAKE_BINARY_DIR}/cargo"
    --target "${VECTO_RUST_TARGET_TRIPLE}" --jobs 1 --package vecto-svg-bridge
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  DEPENDS Cargo.toml Cargo.lock rust-toolchain.toml rust/svg_bridge/Cargo.toml
    rust/svg_bridge/src/lib.rs rust/svg_bridge/src/system_fonts.rs tools/build_text_bridge.py
  VERBATIM)
add_custom_target(vecto_svg_rust_build DEPENDS "${_svg_rust_library}")
add_library(vecto_svg_rust STATIC IMPORTED GLOBAL)
set_target_properties(vecto_svg_rust PROPERTIES IMPORTED_LOCATION "${_svg_rust_library}")
get_target_property(_rust_system_libraries vecto_text_rust INTERFACE_LINK_LIBRARIES)
if(_rust_system_libraries)
  set_property(TARGET vecto_svg_rust PROPERTY INTERFACE_LINK_LIBRARIES "${_rust_system_libraries}")
endif()
add_dependencies(vecto_svg_rust vecto_svg_rust_build)
target_sources(vecto_application PRIVATE src/application/svg_import_editor.cpp)
add_library(vecto_svg STATIC src/application/svg_import.cpp)
target_link_libraries(vecto_svg PUBLIC vecto_output PRIVATE vecto_svg_rust)
target_compile_features(vecto_svg PUBLIC cxx_std_20)
if(TARGET vecto::image_io)
  target_sources(vecto_svg PRIVATE src/application/svg_export.cpp src/application/svg_export_paint.cpp
    src/application/svg_export_swatches.cpp src/application/psd_import.cpp
    src/application/pdf_export.cpp src/application/pdf_export_paint.cpp src/application/pdf_export_setup.cpp
    src/application/pdf_separations.cpp src/application/pdf_separations_color.cpp)
  target_link_libraries(vecto_svg PUBLIC vecto::image_io)
  # The PDF output job plans pages and color through pdf_export_setup.
  if(TARGET vecto_output_renderer)
    target_link_libraries(vecto_output_renderer PRIVATE vecto_svg)
  endif()
endif()
if(MSVC)
  target_compile_options(vecto_svg PRIVATE /EHsc)
  set_property(TARGET vecto_svg PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
if(TARGET Vecto AND TARGET vecto::image_io)
  target_link_libraries(Vecto PRIVATE vecto_svg)
  target_sources(Vecto PRIVATE src/ui/windows/svg_import_dialog.cpp)
endif()
