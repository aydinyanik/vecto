# Every executable in a configuration shares one audited video runtime.
if(NOT IS_DIRECTORY "${VIDEO_ROOT}" OR NOT IS_DIRECTORY "${VIDEO_DEST}")
  message(FATAL_ERROR "Video deployment requires existing SDK and executable directories")
endif()
file(LOCK "${VIDEO_DEST}/.video-deploy.lock" GUARD PROCESS)
file(GLOB libraries "${VIDEO_ROOT}/lib/libav*.so*" "${VIDEO_ROOT}/lib/libsw*.so*")
foreach(source IN ITEMS "${VIDEO_ROOT}/bin/ffmpeg" "${VIDEO_ROOT}/bin/ffprobe" ${libraries})
  execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${source}" "${VIDEO_DEST}/"
    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
  "${VIDEO_ROOT}/licenses" "${VIDEO_DEST}/licenses/video" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
  "${VIDEO_ROOT}/sources" "${VIDEO_DEST}/licenses/video/sources" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different
  "${VIDEO_ROOT}/codec-policy.json" "${VIDEO_DEST}/licenses/video/codec-policy.json" COMMAND_ERROR_IS_FATAL ANY)
