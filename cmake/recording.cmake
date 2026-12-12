# Linux capture uses X11 or a portal-authorized PipeWire stream.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(VECTO_CAPTURE_X11 REQUIRED IMPORTED_TARGET x11 xfixes)
  pkg_check_modules(VECTO_CAPTURE_PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
  add_library(vecto_recording STATIC src/application/recording_encoder.cpp
    src/application/recording_vulkan.cpp src/application/recording_dma.cpp src/application/recording_convert_spirv.cpp
    src/application/recording_x11.cpp src/application/recording_pipewire.cpp src/application/recording_pipewire_api.cpp
    src/application/recording_portal_input.cpp src/application/recording_publication.cpp src/application/recording_input_x11.cpp)
  target_compile_features(vecto_recording PUBLIC cxx_std_20)
  # PipeWire's -pthread changes _REENTRANT; build a matching PCH instead of
  # reusing the plain standard-library donor compiled without that flag.
  target_precompile_headers(vecto_recording PRIVATE <memory> <vector>)
  target_include_directories(vecto_recording PRIVATE "${VECTO_FFMPEG_ROOT}/include")
  target_link_libraries(vecto_recording PUBLIC vecto_video_media
    PRIVATE PkgConfig::VECTO_CAPTURE_X11 vecto_ffmpeg Vulkan::Vulkan ${CMAKE_DL_LIBS})
  # PipeWire headers only: recording_pipewire_api.cpp loads the library at
  # runtime, so Vecto starts on systems without PipeWire.
  target_include_directories(vecto_recording PRIVATE ${VECTO_CAPTURE_PIPEWIRE_INCLUDE_DIRS})
  target_compile_options(vecto_recording PRIVATE ${VECTO_CAPTURE_PIPEWIRE_CFLAGS_OTHER})
  target_link_libraries(Vecto PRIVATE vecto_recording)
  target_compile_definitions(Vecto PRIVATE VECTO_SCREEN_RECORDING=1)
  if(BUILD_TESTING)
    add_executable(vecto-recording-tests tests/recording_tests.cpp tests/recording_gpu_checks.cpp)
    target_link_libraries(vecto-recording-tests PRIVATE vecto_skia_renderer)
    target_include_directories(vecto-recording-tests PRIVATE src)
    target_link_libraries(vecto-recording-tests PRIVATE vecto_recording vecto_output_renderer
      Qt6::Widgets PkgConfig::VECTO_CAPTURE_X11 ${CMAKE_DL_LIBS})
    vecto_deploy_image_io(vecto-recording-tests)
    vecto_deploy_video(vecto-recording-tests)
    add_test(NAME vecto.recording.native COMMAND vecto-recording-tests)
    set_tests_properties(vecto.recording.native PROPERTIES TIMEOUT 60 RESOURCE_LOCK vecto_desktop_ui)
    add_executable(vecto-recording-panel-tests tests/recording_panel_tests.cpp)
    target_link_libraries(vecto-recording-panel-tests PRIVATE vecto_recording_panel Qt6::Widgets)
    target_link_libraries(vecto-recording-panel-tests PRIVATE vecto_file_browser)
    vecto_deploy_image_io(vecto-recording-panel-tests)
    vecto_deploy_video(vecto-recording-panel-tests)
    add_test(NAME vecto.recording.panel COMMAND vecto-recording-panel-tests)
    add_test(NAME vecto.recording.portal_unavailable COMMAND dbus-run-session
      --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/recording_bus.conf --
      $<TARGET_FILE:vecto-recording-panel-tests> --portal-unavailable)
    set_tests_properties(vecto.recording.portal_unavailable PROPERTIES TIMEOUT 30 RESOURCE_LOCK vecto_desktop_ui)
    set_tests_properties(vecto.recording.panel PROPERTIES TIMEOUT 60 RESOURCE_LOCK vecto_desktop_ui)
    add_executable(vecto-recording-portal-tests tests/recording_portal_tests.cpp tests/recording_portal_mock.cpp)
    target_link_libraries(vecto-recording-portal-tests PRIVATE vecto_recording_panel Qt6::Widgets Qt6::DBus)
    vecto_deploy_image_io(vecto-recording-portal-tests)
    vecto_deploy_video(vecto-recording-portal-tests)
    add_test(NAME vecto.recording.portal_mechanisms COMMAND dbus-run-session
      --config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/recording_bus.conf -- $<TARGET_FILE:vecto-recording-portal-tests>)
    set_tests_properties(vecto.recording.portal_mechanisms PROPERTIES TIMEOUT 60 RESOURCE_LOCK vecto_desktop_ui)
    add_executable(vecto-recording-pipewire-tests tests/recording_pipewire_tests.cpp)
    target_link_libraries(vecto-recording-pipewire-tests PRIVATE vecto_recording Qt6::Core PkgConfig::VECTO_CAPTURE_PIPEWIRE)
    # Same -pthread/_REENTRANT mismatch as vecto_recording: own PCH, not the Qt donor.
    target_precompile_headers(vecto-recording-pipewire-tests PRIVATE <memory> <vector>)
    vecto_deploy_image_io(vecto-recording-pipewire-tests)
    vecto_deploy_video(vecto-recording-pipewire-tests)
    add_test(NAME vecto.recording.pipewire_metadata COMMAND ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/tests/recording_pipewire_fixture.py $<TARGET_FILE:vecto-recording-pipewire-tests>)
    set_tests_properties(vecto.recording.pipewire_metadata PROPERTIES TIMEOUT 60 RESOURCE_LOCK vecto_desktop_ui)
  endif()
endif()
