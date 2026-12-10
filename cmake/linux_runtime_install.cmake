# Runtime closure for the installed desktop; the build tree keeps its SDK RPATH.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT TARGET Vecto)
  return()
endif()
set_property(TARGET Vecto PROPERTY INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
qt_generate_deploy_app_script(TARGET Vecto OUTPUT_SCRIPT _vecto_qt_install NO_TRANSLATIONS)
cmake_language(DEFER CALL qt_finalize_target Vecto)
install(SCRIPT "${_vecto_qt_install}")
# Vecto selects the Wayland platform at runtime without linking Qt6::WaylandClient,
# so Qt's deploy omits it. Without these an installed build silently falls back to
# XWayland (no HDR). The plugins' RUNPATH $ORIGIN/../../lib finds the libraries.
set(_qt_plugins "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}")
file(GLOB _wayland_platforms "${_qt_plugins}/platforms/libqwayland-*.so")
file(GLOB _wayland_libraries "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBS}/libQt6WaylandClient.so.6*"
  "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBS}/libQt6WaylandEglClientHwIntegration.so.6*"
  "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBS}/libQt6WlShellIntegration.so.6*")
if(NOT _wayland_platforms OR NOT _wayland_libraries OR NOT IS_DIRECTORY "${_qt_plugins}/wayland-shell-integration")
  message(FATAL_ERROR "The SDK Qt lacks the Wayland client; rerun tools/setup_qt_linux.py")
endif()
install(FILES ${_wayland_platforms} DESTINATION plugins/platforms)
install(FILES ${_wayland_libraries} DESTINATION "${CMAKE_INSTALL_LIBDIR}")
foreach(_type IN ITEMS wayland-shell-integration wayland-decoration-client wayland-graphics-integration-client)
  install(DIRECTORY "${_qt_plugins}/${_type}" DESTINATION plugins)
endforeach()
install(PROGRAMS "${VECTO_FFMPEG_EXECUTABLE}" "${VECTO_FFPROBE_EXECUTABLE}"
  DESTINATION "${CMAKE_INSTALL_BINDIR}")
file(GLOB _video_shared "${VECTO_FFMPEG_ROOT}/lib/libav*.so*" "${VECTO_FFMPEG_ROOT}/lib/libsw*.so*")
install(FILES ${_video_shared} DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(DIRECTORY "${VECTO_FFMPEG_ROOT}/sources/" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/video/sources")
install(FILES "${VECTO_FFMPEG_ROOT}/codec-policy.json" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/video")
foreach(_runtime IN ITEMS OTIO FFMPEG OCIO OIIO)
  if(IS_DIRECTORY "${VECTO_${_runtime}_ROOT}/licenses")
    string(TOLOWER "${_runtime}" _name)
    if(_runtime STREQUAL "FFMPEG")
      set(_name video)
    endif()
    install(DIRECTORY "${VECTO_${_runtime}_ROOT}/licenses/"
      DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/licenses/${_name}")
  endif()
endforeach()
configure_file("${CMAKE_CURRENT_LIST_DIR}/linux_runtime_rpath.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/linux_runtime_rpath.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/linux_runtime_rpath.cmake")
