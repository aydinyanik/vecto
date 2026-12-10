# Vecto character runtime: standalone project. Nothing here includes Vecto headers.
#
#   cmake -S runtime -B out/runtime/<compiler> -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build out/runtime/<compiler> -j <cores, at most 32>
#   ctest --test-dir out/runtime/<compiler> --output-on-failure
#
# On the shared workstation, run builds through the build queue (AGENTS.md rule 18).

cmake_minimum_required(VERSION 3.21)
project(vecto_runtime VERSION 0.1 LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(VECTO_RUNTIME_BUILD_TESTS "Build the runtime tests" ${PROJECT_IS_TOP_LEVEL})

add_subdirectory(core)

# The shared Mesh solver (GAME-002) has its own CMakeLists.txt.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/solver/CMakeLists.txt")
  add_subdirectory(solver)
endif()

add_subdirectory(tools)

if(VECTO_RUNTIME_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
  add_subdirectory(bench)  # GAME-061: the core benchmark
endif()

# GAME-070: the plain C API (runtime/c_api), on for the standalone runtime build.
option(VECTO_RUNTIME_BUILD_C_API "Build the C API (runtime/c_api)" ${PROJECT_IS_TOP_LEVEL})
if(VECTO_RUNTIME_BUILD_C_API)
  add_subdirectory(c_api)
endif()

# The Godot extension (GAME-006). Off by default: it fetches godot-cpp at configure time.
option(VECTO_RUNTIME_BUILD_GODOT "Build the Godot extension (fetches godot-cpp)" OFF)
if(VECTO_RUNTIME_BUILD_GODOT)
  add_subdirectory(godot)
endif()
