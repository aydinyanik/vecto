# Exact local thickness: the Thickness Fill (docs/features/thickness.md).
target_sources(vecto_model PRIVATE
  src/evaluation/thickness_medial.cpp
  src/evaluation/thickness_query.cpp
  src/evaluation/thickness_analysis.cpp)

if(TARGET vecto_skia_renderer)
  target_sources(vecto_skia_renderer PRIVATE
    src/renderer/skia_thickness_material.cpp)
endif()
