target_sources(vecto_model PRIVATE
  src/evaluation/curvature_region.cpp
  src/evaluation/curvature_visibility.cpp
  src/evaluation/curvature_analysis.cpp
  src/evaluation/curvature_heat_map.cpp
  src/evaluation/curvature_field_sampler.cpp
  src/evaluation/growth_field_sampler.cpp
  src/evaluation/growth_source_capture.cpp)

if(TARGET vecto_skia_renderer)
  target_sources(vecto_skia_renderer PRIVATE
    src/renderer/skia_curvature_material.cpp
    src/renderer/skia_curvature_program.cpp
    src/renderer/skia_curvature_shader.cpp
    src/renderer/skia_curvature_parameter.cpp
    src/renderer/skia_growth_solver.cpp
    src/renderer/skia_field_heat_map.cpp)
endif()
