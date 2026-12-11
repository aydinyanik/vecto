# Zint stays a runtime-loaded dependency, never a startup link dependency.
set(_zint_cache "$ENV{VECTO_SDK_CACHE}")
if(NOT _zint_cache)
  cmake_path(GET CMAKE_SOURCE_DIR PARENT_PATH _zint_parent)
  set(_zint_cache "${_zint_parent}/.vecto-sdk-cache")
endif()
file(READ "${CMAKE_SOURCE_DIR}/dependencies.lock.json" _zint_lock)
string(JSON _zint_commit GET "${_zint_lock}" zint commit)
set(_zint_source "${_zint_cache}/sources/zint/zint-${_zint_commit}")
execute_process(COMMAND python "${CMAKE_SOURCE_DIR}/tools/setup_zint.py" --check
  RESULT_VARIABLE _zint_check OUTPUT_QUIET)
if(NOT _zint_check EQUAL 0)
  message(FATAL_ERROR "Locked Zint SDK is missing or modified. Run python tools/setup_zint.py.")
endif()
enable_language(C)
set(ZINT_SHARED ON CACHE BOOL "" FORCE)
set(ZINT_STATIC OFF CACHE BOOL "" FORCE)
set(ZINT_FRONTEND OFF CACHE BOOL "" FORCE)
set(ZINT_USE_QT OFF CACHE BOOL "" FORCE)
set(ZINT_USE_PNG OFF CACHE BOOL "" FORCE)
set(ZINT_USE_GS1SE OFF CACHE BOOL "" FORCE)
set(ZINT_TEST OFF CACHE BOOL "" FORCE)
set(ZINT_UNINSTALL OFF CACHE BOOL "" FORCE)
# libzint.rc defines WIN32_LEAN_AND_MEAN itself; the global definition would make the
# resource compiler warn (RC4005), so the Zint directory does not inherit it.
get_directory_property(_zint_parent_definitions COMPILE_DEFINITIONS)
set(_zint_definitions ${_zint_parent_definitions})
list(REMOVE_ITEM _zint_definitions WIN32_LEAN_AND_MEAN)
set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${_zint_definitions}")
add_subdirectory("${_zint_source}" "${CMAKE_BINARY_DIR}/zint" EXCLUDE_FROM_ALL)
set_directory_properties(PROPERTIES COMPILE_DEFINITIONS "${_zint_parent_definitions}")
set_target_properties(zint PROPERTIES COMPILE_WARNING_AS_ERROR ON)
target_include_directories(vecto_model SYSTEM PRIVATE "${_zint_source}/backend")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Relative to the executable: a distributed binary must not contain the build folder.
  target_compile_definitions(vecto_model PRIVATE
    VECTO_ZINT_LIBRARY="$<PATH:RELATIVE_PATH,$<TARGET_FILE:zint>,${CMAKE_BINARY_DIR}>")
else()
  target_compile_definitions(vecto_model PRIVATE VECTO_ZINT_LIBRARY="$<TARGET_FILE:zint>")
endif()
target_compile_definitions(vecto_model PRIVATE VECTO_ZINT_FILENAME="$<TARGET_FILE_NAME:zint>")
target_link_libraries(vecto_model PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(vecto_model zint)
target_sources(vecto_model PRIVATE
  src/document/barcode_properties.cpp
  src/document/barcode_options.cpp
  src/document/barcode_option_values.cpp
  src/document/barcode_segments.cpp
  src/document/barcode_symbologies.cpp
  src/document/barcode_authored_properties.cpp
  src/geometry/barcode_height.cpp
  src/geometry/barcode_runtime.cpp
  src/geometry/barcode_geometry.cpp)
