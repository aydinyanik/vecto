# vecto_runtime_solver: the Mesh solver shared by Vecto and the game runtime
# (docs/plans/game-character-runtime/solver-extraction.md). No dependencies; nothing here
# includes a Vecto header.
#
# Standalone (cmake -S runtime/solver) it builds with the runtime's rules: C++20, no
# exceptions, no RTTI, floating-point contraction off, no fast-math, warnings as errors,
# and its tests. Inside Vecto (the root CMakeLists.txt adds this directory) cmake/puppet.cmake
# gives it vecto_model's warning and runtime-library settings; the floating-point rule below
# applies in both builds, so Vecto and the runtime compute the same bits (decision D8).
cmake_minimum_required(VERSION 3.25)
project(vecto_runtime_solver LANGUAGES CXX)

add_library(vecto_runtime_solver STATIC
  src/sparse_ldlt.cpp
  src/puppet_mesh_query.cpp
  src/puppet_solver.cpp
  src/puppet_pose.cpp
  src/portable_math.cpp
  src/puppet_order.cpp
  src/rig_curve_follow.cpp  # GAME-014
  src/puppet_map_cache.cpp  # GAME-061
  src/part_draw_order.cpp  # GAME-035
)
target_include_directories(vecto_runtime_solver PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(vecto_runtime_solver PUBLIC cxx_std_20)
set_target_properties(vecto_runtime_solver PROPERTIES CXX_EXTENSIONS OFF)

# Floating point, identical in Vecto and in the runtime: no contraction of a * b + c into
# fused multiply-adds and no fast-math, whatever the compiler's default or the CPU baseline
# (Vecto's clang-cl build targets x86-64-v3, which has FMA, and clang-cl's default
# /fp:precise contracts). MSVC cl's /fp:precise does not contract.
function(vecto_runtime_solver_float target)
  if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(${target} PRIVATE /clang:-ffp-contract=off /clang:-fno-fast-math)
  elseif(MSVC)
    target_compile_options(${target} PRIVATE /fp:precise)
  else()
    target_compile_options(${target} PRIVATE -ffp-contract=off -fno-fast-math)
  endif()
endfunction()
vecto_runtime_solver_float(vecto_runtime_solver)

if(TARGET vecto_model)
  return()
endif()

# The runtime's own rules, for this target and its tests. CMake's default MSVC flags enable
# exceptions (/EHsc); drop them here instead of overriding them per target, which cl
# reports as warning D9025.
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
function(vecto_runtime_solver_rules target)
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF COMPILE_WARNING_AS_ERROR ON)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /EHs-c- /GR-)
    target_compile_definitions(${target} PRIVATE _HAS_EXCEPTIONS=0)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti)
  endif()
endfunction()
vecto_runtime_solver_rules(vecto_runtime_solver)

option(VECTO_RUNTIME_SOLVER_TESTS "Build the solver's standalone tests" ON)
if(VECTO_RUNTIME_SOLVER_TESTS)
  enable_testing()
  add_executable(vecto-runtime-solver-tests tests/puppet_pose_test.cpp)
  target_link_libraries(vecto-runtime-solver-tests PRIVATE vecto_runtime_solver)
  vecto_runtime_solver_rules(vecto-runtime-solver-tests)
  vecto_runtime_solver_float(vecto-runtime-solver-tests)
  set(_reference "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/puppet_solver_reference.txt")
  add_test(NAME vecto.runtime.solver.pose COMMAND vecto-runtime-solver-tests "${_reference}")
  add_executable(vecto-runtime-solver-portable-math-tests tests/portable_math_test.cpp)
  target_link_libraries(vecto-runtime-solver-portable-math-tests PRIVATE vecto_runtime_solver)
  vecto_runtime_solver_rules(vecto-runtime-solver-portable-math-tests)
  vecto_runtime_solver_float(vecto-runtime-solver-portable-math-tests)
  add_test(NAME vecto.runtime.solver.portable_math COMMAND vecto-runtime-solver-portable-math-tests)
  # GAME-014: Curve Follow bit for bit against the numbers Vecto's unchanged code dumped.
  add_executable(vecto-runtime-solver-curve-follow-tests tests/rig_curve_follow_test.cpp)
  target_link_libraries(vecto-runtime-solver-curve-follow-tests PRIVATE vecto_runtime_solver)
  vecto_runtime_solver_rules(vecto-runtime-solver-curve-follow-tests)
  vecto_runtime_solver_float(vecto-runtime-solver-curve-follow-tests)
  add_test(NAME vecto.runtime.solver.curve_follow COMMAND vecto-runtime-solver-curve-follow-tests
           "${CMAKE_CURRENT_SOURCE_DIR}/tests/data/rig_curve_follow_reference.txt")
endif()
