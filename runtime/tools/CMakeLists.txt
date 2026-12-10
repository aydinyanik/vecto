# vecto_runtime_tools: JSON reader and writer, binary writer (also for exporters).
# vchar: the command-line tool.

add_library(vecto_runtime_tools STATIC
  src/binary_io.cpp
  src/constraint_json.cpp
  src/conformance.cpp
  src/conformance_mesh.cpp
  src/conformance_sequence.cpp
  src/conformance_solve.cpp
  src/json_mesh.cpp
  src/json_sequence.cpp
  src/json_skins.cpp  # GAME-032
  src/json_solve.cpp
  src/json_read.cpp
  src/json_value.cpp
  src/json_write.cpp
  src/json_corrections.cpp
  src/conformance_corrections.cpp
  src/conformance_order.cpp
  src/vchar_indices.cpp
  src/json_curve_follow.cpp  # GAME-014
  src/control_json.cpp
  src/clip_json.cpp  # GAME-034
  src/vchar_shapes.cpp  # GAME-034
  src/json_draw_order.cpp  # GAME-035
  src/conformance_draw_order.cpp  # GAME-035
)
target_include_directories(vecto_runtime_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(vecto_runtime_tools PUBLIC vecto_runtime_core)
vecto_runtime_compile_options(vecto_runtime_tools)

add_executable(vchar src/vchar_main.cpp)
target_link_libraries(vchar PRIVATE vecto_runtime_tools)
vecto_runtime_compile_options(vchar)
