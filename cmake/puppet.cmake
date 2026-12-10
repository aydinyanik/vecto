# Rig Binding Mesh method (docs/features/painting-and-animation.md §9): coverage, the
# Puppet mesh and sparse solver, plan and the Mesh binding in the model, and the canvas
# mesh overlay.
target_sources(vecto_model PRIVATE
  src/modifiers/coverage_lattice.cpp
  src/modifiers/puppet_mesh_build.cpp
  src/modifiers/puppet_plan.cpp
  src/modifiers/puppet_jiggle.cpp
  src/modifiers/rig_mesh_binding.cpp
)
# The mesh queries, sparse solver and per-frame posing are the shared runtime solver
# (runtime/solver, also built standalone for the game runtime). Inside Vecto it takes
# vecto_model's warning and runtime-library settings; runtime/solver/CMakeLists.txt turns
# floating-point contraction and fast-math off in both builds, so Vecto and the game
# runtime compute the same bits (decision D8).
if(MSVC)
  target_compile_options(vecto_runtime_solver PRIVATE /W4 /permissive- /EHsc)
  target_compile_definitions(vecto_runtime_solver PUBLIC _ITERATOR_DEBUG_LEVEL=0)
  set_property(TARGET vecto_runtime_solver PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_runtime_solver PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(vecto_model PUBLIC vecto_runtime_solver)
if(TARGET vecto_skia_renderer)
  target_sources(vecto_skia_renderer PRIVATE src/renderer/skia_rig_mesh_overlay.cpp src/renderer/skia_rig_weight_overlay.cpp)
endif()
