# vecto_runtime_core: format loader, pose and track sampling. No exceptions, no RTTI,
# no third-party dependency, no JSON.

cmake_minimum_required(VERSION 3.21)

# Compiler options shared by every runtime target: C++20, the warning set of
# vecto_model as errors, no floating-point contraction and no fast-math.
# NO_EXCEPTIONS also disables exceptions and RTTI (required for core and solver).
if(NOT COMMAND vecto_runtime_compile_options)
  function(vecto_runtime_compile_options target)
    cmake_parse_arguments(ARG "NO_EXCEPTIONS" "" "" ${ARGN})
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
      # MSVC and clang-cl.
      target_compile_options(${target} PRIVATE /W4 /permissive- /WX /utf-8)
      if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # clang-cl: the default model is precise; /fp:precise would turn contraction on.
        target_compile_options(${target} PRIVATE /clang:-ffp-contract=off)
      else()
        # cl: /fp:precise does not contract since Visual Studio 2022 (no /fp:contract).
        target_compile_options(${target} PRIVATE /fp:precise)
      endif()
      if(ARG_NO_EXCEPTIONS)
        target_compile_options(${target} PRIVATE /EHs-c- /GR-)
        target_compile_definitions(${target} PRIVATE _HAS_EXCEPTIONS=0)
      else()
        target_compile_options(${target} PRIVATE /EHsc)
      endif()
    else()
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -ffp-contract=off
                                               -fno-fast-math)
      if(ARG_NO_EXCEPTIONS)
        target_compile_options(${target} PRIVATE -fno-exceptions -fno-rtti)
      endif()
    endif()
  endfunction()
endif()

# CMake's default MSVC flags carry /EHsc; core disables exceptions, and overriding the
# default would make cl warn (D9025). This directory's targets drop it.
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

add_library(vecto_runtime_core STATIC
  src/character.cpp
  src/constraint_program.cpp
  src/constraint_stateful.cpp  # GAME-021
  src/constraint_validate.cpp
  src/events.cpp
  src/format.cpp
  src/instance.cpp
  src/mixer.cpp
  src/mesh_validate.cpp
  src/mixer_events.cpp
  src/sampling.cpp
  src/sequence_attachment.cpp
  src/skinning.cpp
  src/validate.cpp
  src/live_mesh.cpp
  src/solve_validate.cpp
  src/corrections.cpp
  src/mesh_order.cpp
  src/controls.cpp
  src/controls_validate.cpp
  src/path_attachment.cpp
  src/pose_sets.cpp
  src/pose_sleep.cpp  # GAME-061
  src/pose_batch.cpp  # GAME-061
  src/bone_override.cpp  # GAME-052
  src/atlas_variants.cpp  # GAME-044
  src/curve_follow.cpp  # GAME-014
  src/skins.cpp  # GAME-032
  src/clip_bounds.cpp  # GAME-034
  src/clip_validate.cpp  # GAME-034
  src/draw_order.cpp  # GAME-035
)
target_include_directories(vecto_runtime_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
vecto_runtime_compile_options(vecto_runtime_core NO_EXCEPTIONS)
# GAME-011: Live Mesh runs the shared Mesh solver (runtime/solver, its own CMakeLists.txt;
# the including project adds it: runtime/CMakeLists.txt, Vecto's root CMakeLists.txt, the
# Godot extension).
target_link_libraries(vecto_runtime_core PUBLIC vecto_runtime_solver)

# GAME-020: the rig and constraint math shared with Vecto (runtime/rig).
if(NOT TARGET vecto_runtime_rig)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../rig" "${CMAKE_CURRENT_BINARY_DIR}/rig")
endif()
target_link_libraries(vecto_runtime_core PUBLIC vecto_runtime_rig)
