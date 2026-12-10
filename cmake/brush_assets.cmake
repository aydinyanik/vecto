# Built-in brush masks are embedded in the Rust bridge (include_bytes!), so the
# bridge rebuilds when the module or any master PNG changes. The same bridge
# PNG codec persists embedded brush images (src/document/brush_image_codec.cpp).
file(GLOB VECTO_BRUSH_ASSET_PNGS CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/assets/brushes/*/tips/*.png" "${CMAKE_SOURCE_DIR}/assets/brushes/*/grains/*.png")
add_custom_command(OUTPUT "${VECTO_TEXT_RUST_LIBRARY}" APPEND
  DEPENDS rust/text_bridge/src/brush_assets.rs rust/text_bridge/src/png_codec.rs include/vecto/text/brush_assets.h ${VECTO_BRUSH_ASSET_PNGS})
target_sources(vecto_model PRIVATE src/document/brush_image_codec.cpp)
target_sources(vecto_application PRIVATE src/application/brush_assets.cpp
  src/application/brush_preset_media.cpp src/application/brush_preset_paint.cpp)
