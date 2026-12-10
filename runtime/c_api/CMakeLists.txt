# GAME-070: the plain C API of the runtime (include/vecto_runtime.h), as a static library
# (vecto_runtime_c, define VRT_STATIC) and a shared library (vecto_runtime_c_shared, output
# name vecto_runtime) that exports exactly the header's functions. It wraps the core only:
# no JSON, no tool library. See README.md for ownership, threading and the ABI rule.

cmake_minimum_required(VERSION 3.21)
enable_language(C)

# Shared libraries are not built for iOS and Web (engines link the static library there).
if(EMSCRIPTEN OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(_vrt_shared_default OFF)
else()
  set(_vrt_shared_default ON)
endif()
option(VECTO_RUNTIME_C_API_SHARED "Build the shared C API library" ${_vrt_shared_default})

# C targets: C99 and the warning set of the C++ targets, as errors.
function(vecto_runtime_c_compile_options target)
  set_target_properties(${target} PROPERTIES C_STANDARD 99 C_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX /utf-8)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endfunction()

# The core disables exceptions; drop CMake's default /EHsc here too (see core/CMakeLists.txt).
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

set(_vrt_sources
  src/c_api_character.cpp
  src/c_api_instance.cpp
  src/c_api_library.cpp
  src/c_api_mixer.cpp
  src/c_api_output.cpp
  src/c_api_shapes.cpp  # GAME-034
)

add_library(vecto_runtime_c STATIC ${_vrt_sources} include/vecto_runtime.h src/c_api_internal.hpp)
target_include_directories(vecto_runtime_c PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(vecto_runtime_c PUBLIC VRT_STATIC)
target_link_libraries(vecto_runtime_c PRIVATE vecto_runtime_core)
vecto_runtime_compile_options(vecto_runtime_c NO_EXCEPTIONS)

if(VECTO_RUNTIME_C_API_SHARED)
  add_library(vecto_runtime_c_shared SHARED ${_vrt_sources} include/vecto_runtime.h src/c_api_internal.hpp)
  set_target_properties(vecto_runtime_c_shared PROPERTIES
    OUTPUT_NAME vecto_runtime
    VERSION ${PROJECT_VERSION}
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
  target_include_directories(vecto_runtime_c_shared PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_definitions(vecto_runtime_c_shared PRIVATE VRT_BUILDING_LIBRARY)
  target_link_libraries(vecto_runtime_c_shared PRIVATE vecto_runtime_core)
  vecto_runtime_compile_options(vecto_runtime_c_shared NO_EXCEPTIONS)
  # The static libraries linked into the shared one need position-independent code.
  set_target_properties(vecto_runtime_core vecto_runtime_solver vecto_runtime_rig PROPERTIES
    POSITION_INDEPENDENT_CODE ON)
  if(WIN32)
    # A DLL may replace operator new for itself: every allocation goes through the hook.
    target_compile_definitions(vecto_runtime_c_shared PRIVATE VRT_ROUTE_ALL_ALLOCATIONS)
  elseif(APPLE)
    target_link_options(vecto_runtime_c_shared PRIVATE
      "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/src/vecto_runtime.exports")
  else()
    target_link_options(vecto_runtime_c_shared PRIVATE
      "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/vecto_runtime.map")
  endif()

  # The sample: poses a character and writes its triangles as OBJ (sample/vrt_pose_obj.c).
  add_executable(vrt_pose_obj sample/vrt_pose_obj.c)
  target_link_libraries(vrt_pose_obj PRIVATE vecto_runtime_c_shared)
  vecto_runtime_c_compile_options(vrt_pose_obj)
endif()

if(NOT VECTO_RUNTIME_BUILD_TESTS)
  return()
endif()

set(_vrt_samples "${CMAKE_CURRENT_SOURCE_DIR}/../samples")
set(_vrt_binary_samples "${CMAKE_CURRENT_BINARY_DIR}/samples")

# Binary forms of every sample, for the C test and the sample (C cannot read JSON).
file(GLOB _vrt_json_samples CONFIGURE_DEPENDS "${_vrt_samples}/*.vchar.json")
foreach(_json IN LISTS _vrt_json_samples)
  get_filename_component(_name "${_json}" NAME)
  string(REPLACE ".vchar.json" "" _stem "${_name}")
  add_test(NAME vecto_runtime.c_api.convert.${_stem}
           COMMAND vchar convert "${_json}" "${_vrt_binary_samples}/${_stem}.vchar")
  set_tests_properties(vecto_runtime.c_api.convert.${_stem} PROPERTIES FIXTURES_SETUP vrt_binary_samples)
endforeach()
file(MAKE_DIRECTORY "${_vrt_binary_samples}")

set(_vrt_variants static)
if(VECTO_RUNTIME_C_API_SHARED)
  list(APPEND _vrt_variants shared)
endif()
foreach(_variant IN LISTS _vrt_variants)
  if(_variant STREQUAL "static")
    set(_library vecto_runtime_c)
  else()
    set(_library vecto_runtime_c_shared)
  endif()

  # Compiled as C: proves the header is C99 and calls every function.
  add_executable(vecto_runtime_c_api_c_tests_${_variant} tests/c_api_c_tests.c)
  target_link_libraries(vecto_runtime_c_api_c_tests_${_variant} PRIVATE ${_library})
  vecto_runtime_c_compile_options(vecto_runtime_c_api_c_tests_${_variant})
  add_test(NAME vecto_runtime.c_api.c.${_variant}
           COMMAND vecto_runtime_c_api_c_tests_${_variant} "${_vrt_binary_samples}")
  set_tests_properties(vecto_runtime.c_api.c.${_variant} PROPERTIES FIXTURES_REQUIRED vrt_binary_samples)

  # From C++: bit-for-bit equality with the core on every sample, threads, layouts, errors.
  add_executable(vecto_runtime_c_api_tests_${_variant} tests/c_api_tests.cpp)
  target_link_libraries(vecto_runtime_c_api_tests_${_variant} PRIVATE ${_library} vecto_runtime_tools)
  vecto_runtime_compile_options(vecto_runtime_c_api_tests_${_variant})
  add_test(NAME vecto_runtime.c_api.cpp.${_variant} COMMAND vecto_runtime_c_api_tests_${_variant} "${_vrt_samples}")

  # No allocation per frame after warm-up, counted through the allocator hook.
  add_executable(vecto_runtime_c_api_alloc_tests_${_variant} tests/c_api_alloc_tests.cpp)
  target_link_libraries(vecto_runtime_c_api_alloc_tests_${_variant} PRIVATE ${_library} vecto_runtime_tools)
  vecto_runtime_compile_options(vecto_runtime_c_api_alloc_tests_${_variant})
  if(_variant STREQUAL "shared" AND WIN32)
    target_compile_definitions(vecto_runtime_c_api_alloc_tests_${_variant} PRIVATE VRT_TEST_ROUTED)
  endif()
  add_test(NAME vecto_runtime.c_api.alloc.${_variant}
           COMMAND vecto_runtime_c_api_alloc_tests_${_variant} "${_vrt_samples}")
endforeach()

if(VECTO_RUNTIME_C_API_SHARED)
  # The shared library's exports equal the header's functions.
  add_executable(vecto_runtime_c_api_exports_tests tests/c_api_exports_tests.cpp)
  target_link_libraries(vecto_runtime_c_api_exports_tests PRIVATE vecto_runtime_c_shared ${CMAKE_DL_LIBS})
  vecto_runtime_compile_options(vecto_runtime_c_api_exports_tests)
  add_test(NAME vecto_runtime.c_api.exports
           COMMAND vecto_runtime_c_api_exports_tests "${CMAKE_CURRENT_SOURCE_DIR}/include/vecto_runtime.h"
                   "${CMAKE_CURRENT_SOURCE_DIR}/tests/c_api_c_tests.c")

  # The sample's OBJ against `vchar pose --vertices --indices`: regions, and Live Mesh with
  # In Front re-stacking.
  add_executable(vecto_runtime_c_api_obj_compare tests/obj_compare.cpp)
  vecto_runtime_compile_options(vecto_runtime_c_api_obj_compare)
  foreach(_case "cutout_minimal|walk|12" "fold_arm|fold|3")
    string(REPLACE "|" ";" _case "${_case}")
    list(GET _case 0 _stem)
    list(GET _case 1 _action)
    list(GET _case 2 _frame)
    add_test(NAME vecto_runtime.c_api.sample.${_stem}
             COMMAND "${CMAKE_COMMAND}" -DVCHAR=$<TARGET_FILE:vchar> -DSAMPLE=$<TARGET_FILE:vrt_pose_obj>
                     -DCOMPARE=$<TARGET_FILE:vecto_runtime_c_api_obj_compare>
                     "-DFILE=${_vrt_binary_samples}/${_stem}.vchar" "-DACTION=${_action}" "-DFRAME=${_frame}"
                     "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/sample_${_stem}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_obj.cmake")
    set_tests_properties(vecto_runtime.c_api.sample.${_stem} PROPERTIES FIXTURES_REQUIRED vrt_binary_samples)
  endforeach()
endif()
