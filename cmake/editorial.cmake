target_sources(vecto_application PRIVATE src/application/audio_fx_editor.cpp src/application/artboard_audio_editor.cpp)

if(TARGET Vecto AND TARGET vecto_otio)
  target_sources(Vecto PRIVATE src/ui/windows/editorial_dialog.cpp)
  target_link_libraries(Vecto PRIVATE vecto::otio)
  target_compile_definitions(Vecto PRIVATE VECTO_OTIO_EDITORIAL=1)
endif()

if(BUILD_TESTING AND TARGET vecto_otio AND TARGET vecto_video_media AND TARGET Qt6::Widgets)
  add_executable(vecto-editorial-tests tests/editorial_tests.cpp tests/editorial_audio_checks.cpp tests/artboard_composition_checks.cpp
    tests/editorial_retime_checks.cpp tests/audio_fx_checks.cpp tests/audio_field_ui_checks.cpp tests/audio_filter_checks.cpp tests/audio_stereo_checks.cpp tests/audio_eq_checks.cpp tests/audio_wah_checks.cpp
    tests/audio_compressor_checks.cpp tests/audio_gate_checks.cpp tests/audio_delay_checks.cpp tests/audio_delay_modulation_checks.cpp
    tests/audio_reverb_checks.cpp tests/audio_reverb_response_checks.cpp
    tests/audio_distortion_checks.cpp tests/audio_distortion_response_checks.cpp tests/audio_distortion_extended_checks.cpp
    tests/audio_chorus_checks.cpp tests/audio_chorus_response_checks.cpp
    tests/audio_tremolo_checks.cpp tests/audio_tremolo_response_checks.cpp
    tests/audio_phaser_checks.cpp tests/audio_phaser_response_checks.cpp
    tests/audio_vibrato_checks.cpp tests/audio_vibrato_response_checks.cpp)
  target_link_libraries(vecto-editorial-tests PRIVATE vecto_skia_renderer)
  target_include_directories(vecto-editorial-tests PRIVATE src)
  target_link_libraries(vecto-editorial-tests PRIVATE vecto::otio vecto_video_media
    OTIO::opentimelineio Qt6::Widgets vecto_output_renderer vecto_linked_media_ui)
  vecto_deploy_image_io(vecto-editorial-tests)
  vecto_deploy_video(vecto-editorial-tests)
  add_test(NAME vecto.otio.editorial COMMAND vecto-editorial-tests "${CMAKE_SOURCE_DIR}/out/agent-logs/audio-fx/afx-013c-evidence/editorial")
  set_tests_properties(vecto.otio.editorial PROPERTIES TIMEOUT 90 RESOURCE_LOCK vecto_desktop_ui)
  add_executable(vecto-audio-probe-tests tests/audio_probe_tests.cpp tests/audio_live_checks.cpp tests/audio_waveform_checks.cpp tests/audio_probe_editor_checks.cpp tests/audio_preroll_checks.cpp)
  target_link_libraries(vecto-audio-probe-tests PRIVATE vecto_application vecto_video_media)
  target_include_directories(vecto-audio-probe-tests PRIVATE src)
  vecto_deploy_image_io(vecto-audio-probe-tests)
  vecto_deploy_video(vecto-audio-probe-tests)
  add_test(NAME vecto.audio.probe COMMAND vecto-audio-probe-tests "${CMAKE_SOURCE_DIR}/out/agent-logs/audio-fx/afx-013c-evidence/probe")
  set_tests_properties(vecto.audio.probe PROPERTIES TIMEOUT 90)
  add_executable(vecto-audio-output-tests tests/audio_output_tests.cpp)
  target_include_directories(vecto-audio-output-tests PRIVATE src)
  target_link_libraries(vecto-audio-output-tests PRIVATE vecto_application vecto_video_media)
  if(MSVC)
    target_compile_options(vecto-editorial-tests PRIVATE /EHsc)
    target_compile_options(vecto-audio-probe-tests PRIVATE /EHsc)
    target_compile_options(vecto-audio-output-tests PRIVATE /EHsc)
  endif()
  vecto_deploy_image_io(vecto-audio-output-tests)
  vecto_deploy_video(vecto-audio-output-tests)
  add_test(NAME vecto.audio.output COMMAND vecto-audio-output-tests "${CMAKE_SOURCE_DIR}/out/agent-logs/audio-fx/afx-004a-evidence/pcm")
  set_tests_properties(vecto.audio.output PROPERTIES TIMEOUT 90)
endif()
