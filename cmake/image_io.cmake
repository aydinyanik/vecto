option(VECTO_ENABLE_IMAGE_IO "Build the pinned OIIO file adapter" ON)
set(VECTO_OIIO_ROOT "" CACHE PATH "Verified OIIO 3.1.17.0 install prefix")
if(NOT VECTO_ENABLE_IMAGE_IO OR NOT TARGET vecto_color)
  message(STATUS "Image I/O unavailable: the image and managed-color adapters are required")
  return()
endif()
if(NOT VECTO_OIIO_ROOT)
  if(DEFINED ENV{VECTO_SDK_CACHE})
    set(_image_cache "$ENV{VECTO_SDK_CACHE}")
  else()
    get_filename_component(_image_cache "${CMAKE_SOURCE_DIR}/../.vecto-sdk-cache" ABSOLUTE)
  endif()
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(VECTO_OIIO_ROOT "${_image_cache}/installed/image/oiio-3.1.17.0-linux-x64-shared-release")
  else()
    set(VECTO_OIIO_ROOT "${_image_cache}/installed/image/oiio-3.1.17.0-msvc-x64-shared-release")
  endif()
endif()
if(NOT EXISTS "${VECTO_OIIO_ROOT}/vecto-image-sdk.json")
  message(STATUS "Verified OIIO SDK absent; run python tools/setup_oiio.py --build")
  return()
endif()
find_program(_image_python python REQUIRED)
set(_image_recipe setup_oiio.py)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_image_recipe setup_image_linux.py)
endif()
execute_process(COMMAND "${_image_python}" "${CMAKE_SOURCE_DIR}/tools/${_image_recipe}"
  --check --prefix "${VECTO_OIIO_ROOT}" RESULT_VARIABLE _image_verified
  OUTPUT_QUIET ERROR_VARIABLE _image_error)
if(NOT _image_verified EQUAL 0)
  message(FATAL_ERROR "OIIO SDK provenance verification failed: ${_image_error}")
endif()
set(OpenImageIO_DIR "${VECTO_OIIO_ROOT}/lib/cmake/OpenImageIO")
set(Imath_DIR "${VECTO_IMATH_DIR}")
find_package(OpenImageIO 3.1.17.0 EXACT CONFIG REQUIRED
  PATHS "${OpenImageIO_DIR}" NO_DEFAULT_PATH)
add_library(vecto_image_io STATIC src/image_io/decode.cpp src/image_io/encode.cpp
  src/image_io/exr.cpp src/image_io/exr_passes.cpp src/image_io/exr_reader.cpp src/image_io/exr_cryptomatte.cpp src/image_io/capabilities.cpp src/image_io/stream_output.cpp
  src/image_io/icc_profile.cpp src/image_io/cmyk_jpeg.cpp src/image_io/cmyk_tiff.cpp src/image_io/psd_layers.cpp
  src/image_io/psd_input.cpp src/image_io/texture_pixels.cpp src/image_io/byte_source.cpp)
add_library(vecto::image_io ALIAS vecto_image_io)
target_include_directories(vecto_image_io PUBLIC include)
# libjpeg-turbo and OpenEXR Core are linked directly below. On Windows the OIIO SDK is
# /MD while Vecto is /MT, so they come from /MT copies of the same pinned sources
# (tools/setup_image_static_windows.py); Linux uses the OIIO SDK's own copies.
set(_image_direct_root "${VECTO_OIIO_ROOT}")
if(WIN32)
  get_filename_component(_image_direct_root
    "${VECTO_OIIO_ROOT}/../oiio-3.1.17.0-msvc-x64-mt-static-direct" ABSOLUTE)
  execute_process(COMMAND "${_image_python}" "${CMAKE_SOURCE_DIR}/tools/setup_image_static_windows.py"
    --check RESULT_VARIABLE _image_static_verified OUTPUT_QUIET ERROR_VARIABLE _image_static_error)
  if(NOT _image_static_verified EQUAL 0)
    message(FATAL_ERROR "Static /MT image libraries missing or changed; run "
      "python tools/setup_image_static_windows.py --build: ${_image_static_error}")
  endif()
endif()
# ICC-005: OIIO converts CMYK JPEG to RGB itself, so raw ink samples are read with the
# same pinned static libjpeg-turbo the OIIO SDK was built with (not exported by OIIO).
# PASS-001 render passes read only the requested channels through the OpenEXR Core
# library the OIIO SDK pins (OIIO does not export its symbols).
if(WIN32)
  # Defined (or re-pointed) by hand under the usual target names, which tests also link:
  # the OIIO package may already have created OpenEXR targets for its /MD copies.
  foreach(_direct IN ITEMS "libjpeg-turbo::jpeg-static|jpeg-static.lib|include"
      "OpenEXR::OpenEXRCore|OpenEXRCore-3_4.lib|include;include/OpenEXR")
    string(REPLACE "|" ";" _direct "${_direct}")
    list(POP_FRONT _direct _direct_target _direct_file)
    if(NOT TARGET ${_direct_target})
      add_library(${_direct_target} STATIC IMPORTED GLOBAL)
    endif()
    list(TRANSFORM _direct PREPEND "${_image_direct_root}/")
    # openexr_config.h includes ImathConfig.h (the /MT copy beside these libraries).
    list(APPEND _direct "${_image_direct_root}/include/Imath")
    set_target_properties(${_direct_target} PROPERTIES
      IMPORTED_LOCATION "${_image_direct_root}/lib/${_direct_file}"
      IMPORTED_LOCATION_RELEASE "${_image_direct_root}/lib/${_direct_file}"
      IMPORTED_LOCATION_DEBUG "${_image_direct_root}/lib/${_direct_file}"
      INTERFACE_INCLUDE_DIRECTORIES "${_direct}"
      INTERFACE_LINK_LIBRARIES "")
  endforeach()
  set(_image_direct_libraries libjpeg-turbo::jpeg-static OpenEXR::OpenEXRCore)
else()
  find_package(libjpeg-turbo CONFIG REQUIRED PATHS "${_image_direct_root}/lib/cmake/libjpeg-turbo" NO_DEFAULT_PATH)
  find_package(OpenEXR CONFIG REQUIRED PATHS "${_image_direct_root}/lib/cmake/OpenEXR" NO_DEFAULT_PATH)
  set(_image_direct_libraries libjpeg-turbo::jpeg-static OpenEXR::OpenEXRCore)
endif()
# Photoshop ZIP channels inflate with the verified static zlib of the OCIO SDK, the
# copy the OIIO and OpenCV codecs already reuse; there is no second bundled zlib.
if(WIN32)
  # The OCIO SDK's zlibstatic is /MD; Vecto links the /MT copy of the same source.
  set(VECTO_ZLIB_INCLUDE_DIR "${_image_direct_root}/include")
  set(VECTO_ZLIB_LIBRARY "${_image_direct_root}/lib/zlibstatic.lib")
else()
  find_path(VECTO_ZLIB_INCLUDE_DIR zlib.h PATHS "${VECTO_OCIO_ROOT}/include" NO_DEFAULT_PATH REQUIRED)
  find_library(VECTO_ZLIB_LIBRARY NAMES zlibstatic libz.a z PATHS "${VECTO_OCIO_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
endif()
target_include_directories(vecto_image_io SYSTEM PRIVATE "${VECTO_ZLIB_INCLUDE_DIR}")
target_link_libraries(vecto_image_io PUBLIC vecto::color PRIVATE OpenImageIO::OpenImageIO
  ${_image_direct_libraries} "${VECTO_ZLIB_LIBRARY}")
target_compile_features(vecto_image_io PUBLIC cxx_std_20)
if(MSVC)
  target_compile_options(vecto_image_io PRIVATE /EHsc)
  set_property(TARGET vecto_image_io PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
function(vecto_deploy_image_io target)
  vecto_deploy_color(${target})
  if(WIN32)
    foreach(_library OpenImageIO OpenImageIO_Util)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
          $<TARGET_FILE:OpenImageIO::${_library}> $<TARGET_FILE_DIR:${target}> VERBATIM)
    endforeach()
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${VECTO_OIIO_ROOT}/licenses"
        "$<TARGET_FILE_DIR:${target}>/licenses/image" VERBATIM)
    file(GLOB _image_crt "${VECTO_OIIO_ROOT}/bin/msvcp*.dll"
      "${VECTO_OIIO_ROOT}/bin/vcruntime*.dll" "${VECTO_OIIO_ROOT}/bin/concrt*.dll")
    foreach(_runtime IN LISTS _image_crt)
      add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_runtime}"
          $<TARGET_FILE_DIR:${target}> VERBATIM)
    endforeach()
  endif()
endfunction()
