option(VECTO_ENABLE_COLOR "Build the pinned OCIO adapter and managed-color proof" ON)
set(VECTO_OCIO_ROOT "" CACHE PATH "Verified OCIO 2.5.2 shared install prefix")
if(NOT VECTO_ENABLE_COLOR)
  message(STATUS "Managed color adapter disabled; COLOR-001 is unavailable")
  return()
endif()
if(NOT VECTO_OCIO_ROOT)
  if(DEFINED ENV{VECTO_SDK_CACHE})
    set(_color_cache "$ENV{VECTO_SDK_CACHE}")
  else()
    get_filename_component(_color_cache "${CMAKE_SOURCE_DIR}/../.vecto-sdk-cache" ABSOLUTE)
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(VECTO_OCIO_ROOT "${_color_cache}/installed/color/ocio-2.5.2-linux-x64-shared-release")
  else()
    set(VECTO_OCIO_ROOT "${_color_cache}/installed/color/ocio-2.5.2-msvc-x64-shared-release")
  endif()
endif()
# Imath for code Vecto links directly (Alembic, OTIO, image I/O). On Windows the OCIO
# SDK's static Imath is /MD while Vecto is /MT, so a /MT copy of the same locked source
# is used (tools/setup_image_static_windows.py); OCIO's own DLL keeps its copy.
if(WIN32)
  get_filename_component(VECTO_IMATH_DIR
    "${VECTO_OCIO_ROOT}/../../image/oiio-3.1.17.0-msvc-x64-mt-static-direct/lib/cmake/Imath" ABSOLUTE)
else()
  set(VECTO_IMATH_DIR "${VECTO_OCIO_ROOT}/lib/cmake/Imath")
endif()
if(NOT EXISTS "${VECTO_OCIO_ROOT}/vecto-color-sdk.json")
  message(STATUS "Verified OCIO SDK absent; run python tools/setup_ocio.py --build")
  return()
endif()
find_program(_color_python python REQUIRED)
set(_color_recipe setup_ocio.py)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_color_recipe setup_color_linux.py)
endif()
execute_process(COMMAND "${_color_python}" "${CMAKE_SOURCE_DIR}/tools/${_color_recipe}"
  --check --prefix "${VECTO_OCIO_ROOT}" RESULT_VARIABLE _color_verified
  OUTPUT_QUIET ERROR_VARIABLE _color_verification_error)
if(NOT _color_verified EQUAL 0)
  message(FATAL_ERROR "OCIO SDK provenance verification failed: ${_color_verification_error}")
endif()
# Do not allow an unrelated cached package directory to override the verified root.
set(OpenColorIO_DIR "${VECTO_OCIO_ROOT}/lib/cmake/OpenColorIO")
find_package(OpenColorIO 2.5.2 EXACT CONFIG QUIET
  PATHS "${VECTO_OCIO_ROOT}/lib/cmake/OpenColorIO" NO_DEFAULT_PATH)
if(NOT OpenColorIO_FOUND)
  message(STATUS "Pinned OCIO unavailable; managed-color proof cannot run")
  return()
endif()
file(READ "${CMAKE_SOURCE_DIR}/assets/color/vecto-srgb-v1.ocio" VECTO_BUNDLED_COLOR_CONFIG)
file(SHA256 "${CMAKE_SOURCE_DIR}/assets/color/vecto-srgb-v1.ocio" VECTO_BUNDLED_COLOR_CONFIG_SHA256)
configure_file("${CMAKE_SOURCE_DIR}/cmake/bundled_color_config.hpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/bundled_color_config.hpp" @ONLY)
add_library(vecto_color STATIC src/color/ocio_transform.cpp src/color/processor.cpp src/color/icc.cpp
  src/color/cmyk_converter.cpp
  src/color/display_transform.cpp src/color/proof_transform.cpp)
add_library(vecto::color ALIAS vecto_color)
target_link_libraries(vecto_color PUBLIC vecto_content_hash)
target_include_directories(vecto_color PUBLIC include PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# LittleCMS stays private: include/vecto/color/icc.hpp exposes adapter values only.
target_link_libraries(vecto_color PRIVATE OpenColorIO::OpenColorIO vecto_lcms2)
target_compile_features(vecto_color PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(vecto_color PRIVATE /EHsc)
  set_property(TARGET vecto_color PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()

function(vecto_deploy_color target)
  if(WIN32)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenColorIO::OpenColorIO>
        $<TARGET_FILE_DIR:${target}>
      COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${VECTO_OCIO_ROOT}/licenses"
        "$<TARGET_FILE_DIR:${target}>/licenses/color"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lcms2_source}/LICENSE"
        "$<TARGET_FILE_DIR:${target}>/licenses/color/LittleCMS-LICENSE.txt" VERBATIM)
  endif()
endfunction()
