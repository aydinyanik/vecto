# The original SVG assets remain the source of truth for canvas icons.
# Embed vector paths at build time; rendering needs neither Qt nor file IO.
file(GLOB _parameter_icon_assets CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/app/icons/*.svg")
set(_parameter_icons_source "${CMAKE_CURRENT_BINARY_DIR}/generated/renderer_icons.cpp")
add_custom_command(OUTPUT "${_parameter_icons_source}"
  COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/embed_lucide_icons.py"
    --assets "${CMAKE_SOURCE_DIR}/assets/app/icons" --output "${_parameter_icons_source}"
  DEPENDS "${CMAKE_SOURCE_DIR}/tools/embed_lucide_icons.py" ${_parameter_icon_assets}
  VERBATIM)
target_sources(vecto_skia_renderer PRIVATE "${_parameter_icons_source}")
