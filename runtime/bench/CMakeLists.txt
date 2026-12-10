# GAME-061: the core benchmark (docs/plans/game-character-runtime.md, section 8). A plain
# program, no framework: vecto_runtime_bench <samples directory> [--quick] [--runs N]
# [--json <file>]. CI runs it with --quick (runtime-core.yml).

add_executable(vecto_runtime_bench
  bench_main.cpp
  bench_live_mesh.cpp
  synthetic.cpp
  bench.hpp
  synthetic.hpp
)
# The Live Mesh sub-timings read the shared factors (core/src/live_mesh_shared.hpp).
target_include_directories(vecto_runtime_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../core/src")
target_link_libraries(vecto_runtime_bench PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vecto_runtime_bench)

# The core size probe: the core's public API linked alone, and the same program without it;
# the difference of their code sections is the core's machine code (size_probe.cpp).
add_executable(vecto_runtime_size_probe size_probe.cpp)
target_link_libraries(vecto_runtime_size_probe PRIVATE vecto_runtime_core)
vecto_runtime_compile_options(vecto_runtime_size_probe)
add_executable(vecto_runtime_size_probe_empty size_probe.cpp)
target_compile_definitions(vecto_runtime_size_probe_empty PRIVATE VECTO_RUNTIME_SIZE_PROBE_EMPTY)
vecto_runtime_compile_options(vecto_runtime_size_probe_empty)
