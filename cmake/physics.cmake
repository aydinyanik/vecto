option(VECTO_ENABLE_PHYSICS "Build the locked Box2D physics evaluation boundary" ON)
if(NOT VECTO_ENABLE_PHYSICS)
  return()
endif()
set(_physics_cache "$ENV{VECTO_SDK_CACHE}")
if(NOT _physics_cache)
  cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH _physics_parent)
  set(_physics_cache "${_physics_parent}/.vecto-sdk-cache")
endif()
file(READ "${CMAKE_SOURCE_DIR}/dependencies.lock.json" _physics_lock)
string(JSON _physics_commit GET "${_physics_lock}" box2d commit)
string(JSON _physics_hash GET "${_physics_lock}" box2d sha256)
set(_physics_archive "${_physics_cache}/archives/box2d/${_physics_commit}.tar.gz")
set(_physics_source "${_physics_cache}/sources/box2d/box2d-${_physics_commit}")
if(NOT EXISTS "${_physics_archive}" OR NOT EXISTS "${_physics_source}/CMakeLists.txt")
  message(FATAL_ERROR "Locked Box2D SDK is missing. Run python tools/setup_box2d.py, or configure intent-only with -DVECTO_ENABLE_PHYSICS=OFF. Configure never downloads dependencies.")
endif()
file(SHA256 "${_physics_archive}" _physics_actual)
if(NOT _physics_actual STREQUAL _physics_hash)
  message(FATAL_ERROR "Box2D archive checksum differs from dependencies.lock.json")
endif()
execute_process(COMMAND python "${CMAKE_SOURCE_DIR}/tools/setup_box2d.py" --check
  RESULT_VARIABLE _physics_check OUTPUT_QUIET)
if(NOT _physics_check EQUAL 0)
  message(FATAL_ERROR "Box2D cached source does not match its pinned archive")
endif()
enable_language(C)
set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX2D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(BOX2D_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BOX2D_DOCS OFF CACHE BOOL "" FORCE)
add_subdirectory("${_physics_source}" "${CMAKE_BINARY_DIR}/box2d" EXCLUDE_FROM_ALL)
set_property(TARGET box2d PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND MSVC)
  # Box2D passes MSVC's /Wall, which clang-cl maps to -Weverything (C89 and padding
  # diagnostics). Use the same -Wall -Wextra level Box2D picks for clang elsewhere.
  get_target_property(_box2d_options box2d COMPILE_OPTIONS)
  list(TRANSFORM _box2d_options REPLACE "^/Wall$" "/W4")
  set_property(TARGET box2d PROPERTY COMPILE_OPTIONS ${_box2d_options})
endif()
add_library(vecto_physics_response STATIC src/physics/physics_constraint_response.cpp
  src/physics/physics_contact_response.cpp src/physics/box2d_constraint_response.cpp src/physics/box2d_contact_response.cpp)
target_include_directories(vecto_physics_response PRIVATE include src/physics)
target_link_libraries(vecto_physics_response PUBLIC box2d)
target_compile_features(vecto_physics_response PUBLIC cxx_std_20)
set_property(TARGET vecto_physics_response PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
add_library(vecto_physics_fluid STATIC src/physics/flip_fluid_constraints.cpp src/physics/flip_fluid_grid.cpp
  src/physics/flip_fluid_pressure.cpp src/physics/flip_fluid_transport.cpp src/physics/flip_fluid_step.cpp
  src/physics/flip_fluid_boundaries.cpp src/physics/flip_fluid_boundary_index.cpp src/physics/flip_fluid_boundary_response.cpp
  src/physics/flip_fluid_boundary_grid.cpp src/physics/flip_fluid_boundary_pressure.cpp src/physics/flip_fluid_boundary_step.cpp
  src/physics/flip_granular.cpp src/physics/fluid_foam.cpp)
target_include_directories(vecto_physics_fluid PRIVATE include src/physics)
target_link_libraries(vecto_physics_fluid PUBLIC vecto_physics_response)
target_compile_features(vecto_physics_fluid PUBLIC cxx_std_20)
set_property(TARGET vecto_physics_fluid PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
# The Box2D adapter is part of the model: evaluation drives the physics worker, and the
# worker samples fields, particles and the playback cache.
target_sources(vecto_model PRIVATE src/physics/box2d_adapter.cpp src/physics/box2d_task_scheduler.cpp
  src/physics/physics_worker.cpp src/physics/box2d_fluid.cpp src/physics/box2d_fluid_geometry.cpp
  src/physics/box2d_fluid_constraints.cpp src/physics/box2d_fluid_frames.cpp src/physics/box2d_fluid_particles.cpp
  src/physics/box2d_walls.cpp src/physics/physics_fracture.cpp src/physics/fracture_cells.cpp)
target_link_libraries(vecto_model PRIVATE box2d vecto_physics_fluid)

install(FILES "${_physics_source}/LICENSE" DESTINATION licenses RENAME Box2D-MIT.txt)

if(MSVC)
  target_compile_options(vecto_physics_response PRIVATE /EHsc)
  target_compile_options(vecto_physics_fluid PRIVATE /EHsc)
endif()
