# Video encoding stays outside Qt and the authoritative document model.
set(VECTO_FFMPEG_ROOT "" CACHE PATH "Audited restricted shared FFmpeg runtime prefix")
if(NOT VECTO_FFMPEG_ROOT AND DEFINED ENV{VECTO_SDK_CACHE})
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(VECTO_FFMPEG_ROOT "$ENV{VECTO_SDK_CACHE}/installed/video/ffmpeg-9.0.2-vulkan-spike-linux-x64")
  else()
    set(VECTO_FFMPEG_ROOT "$ENV{VECTO_SDK_CACHE}/installed/video/ffmpeg-9.0.2-open-windows-x64")
  endif()
endif()
set(VECTO_FFMPEG_EXECUTABLE "${VECTO_FFMPEG_ROOT}/bin/ffmpeg${CMAKE_EXECUTABLE_SUFFIX}")
set(VECTO_FFPROBE_EXECUTABLE "${VECTO_FFMPEG_ROOT}/bin/ffprobe${CMAKE_EXECUTABLE_SUFFIX}")
if(NOT EXISTS "${VECTO_FFMPEG_EXECUTABLE}" OR NOT EXISTS "${VECTO_FFPROBE_EXECUTABLE}")
  message(FATAL_ERROR "Restricted FFmpeg is required. Set VECTO_FFMPEG_ROOT; on Linux run python tools/setup_video_linux.py --build")
endif()
find_program(_video_python python REQUIRED)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  execute_process(COMMAND "${_video_python}" "${CMAKE_SOURCE_DIR}/tools/setup_video_vulkan.py"
    --check RESULT_VARIABLE _video_verified OUTPUT_QUIET ERROR_VARIABLE _video_error)
  if(NOT VECTO_FFMPEG_ROOT STREQUAL "$ENV{VECTO_SDK_CACHE}/installed/video/ffmpeg-9.0.2-vulkan-spike-linux-x64")
    message(FATAL_ERROR "Linux video requires the exact audited FFmpeg 9.0.2 prefix")
  endif()
  if(NOT _video_verified EQUAL 0)
    message(FATAL_ERROR "Restricted FFmpeg verification failed: ${_video_error}")
  endif()
else()
  execute_process(COMMAND "${_video_python}" "${CMAKE_SOURCE_DIR}/tools/video_codec_policy.py"
    "${VECTO_FFMPEG_ROOT}" RESULT_VARIABLE _video_verified OUTPUT_QUIET ERROR_VARIABLE _video_error)
  if(NOT _video_verified EQUAL 0)
    message(FATAL_ERROR "Restricted FFmpeg codec audit failed: ${_video_error}")
  endif()
endif()
foreach(_required licenses sources/build-recipe.json codec-policy.json)
  if(NOT EXISTS "${VECTO_FFMPEG_ROOT}/${_required}")
    message(FATAL_ERROR "Restricted FFmpeg requires matching notices, source and audit: ${_required}")
  endif()
endforeach()
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(vecto_ffmpeg INTERFACE)
  target_include_directories(vecto_ffmpeg INTERFACE "${VECTO_FFMPEG_ROOT}/include")
  foreach(_library avformat avcodec swscale swresample avutil)
    if(WIN32)
      target_link_libraries(vecto_ffmpeg INTERFACE "${VECTO_FFMPEG_ROOT}/lib/${_library}.lib")
    else()
      target_link_libraries(vecto_ffmpeg INTERFACE "${VECTO_FFMPEG_ROOT}/lib/lib${_library}.so")
    endif()
  endforeach()
endif()
function(vecto_deploy_video target)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    # Many executables share this directory. Serialize only their deployment,
    # so simultaneous links cannot overwrite the same large source archive.
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} "-DVIDEO_ROOT=${VECTO_FFMPEG_ROOT}"
        "-DVIDEO_DEST=$<TARGET_FILE_DIR:${target}>"
        -P "${CMAKE_SOURCE_DIR}/cmake/video_deploy.cmake" VERBATIM)
    return()
  endif()
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VECTO_FFMPEG_EXECUTABLE}" "$<TARGET_FILE_DIR:${target}>/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VECTO_FFPROBE_EXECUTABLE}" "$<TARGET_FILE_DIR:${target}>/" VERBATIM)
  if(EXISTS "${VECTO_FFMPEG_ROOT}/licenses")
    add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
      "${VECTO_FFMPEG_ROOT}/licenses" "$<TARGET_FILE_DIR:${target}>/licenses/video" VERBATIM)
  endif()
  if(WIN32)
    file(GLOB _video_dlls "${VECTO_FFMPEG_ROOT}/bin/*.dll")
    foreach(_dll IN LISTS _video_dlls)
      add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_dll}" "$<TARGET_FILE_DIR:${target}>/" VERBATIM)
    endforeach()
  else()
    set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    file(GLOB _video_libraries "${VECTO_FFMPEG_ROOT}/lib/libav*.so*" "${VECTO_FFMPEG_ROOT}/lib/libsw*.so*")
    foreach(_library IN LISTS _video_libraries)
      add_custom_command(TARGET ${target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_library}" "$<TARGET_FILE_DIR:${target}>/" VERBATIM)
    endforeach()
  endif()
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${VECTO_FFMPEG_ROOT}/sources" "$<TARGET_FILE_DIR:${target}>/licenses/video/sources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VECTO_FFMPEG_ROOT}/codec-policy.json"
      "$<TARGET_FILE_DIR:${target}>/licenses/video/codec-policy.json" VERBATIM)
endfunction()
