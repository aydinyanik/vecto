# CPANEL-001..006 Color panel color math (harmonies, metrics, recolor, palettes).
target_sources(vecto_application PRIVATE
  src/application/color_harmony.cpp
  src/application/color_metrics.cpp
  src/application/color_recolor.cpp)
# Document color and compositing commands kept beside editor.cpp (ColorCommands members).
target_sources(vecto_application PRIVATE src/application/compositing_precision_editor.cpp)
