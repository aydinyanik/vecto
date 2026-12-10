if(NOT TARGET vecto_output_renderer OR NOT TARGET vecto_output_resources)
  return()
endif()

# Parse/plan once: the executable and focused metadata-only tests use this library.
add_library(vecto_cli_support STATIC src/cli/cli_options.cpp src/cli/cli_plan.cpp
  src/cli/cli_character.cpp)
target_include_directories(vecto_cli_support PUBLIC include src)
target_compile_features(vecto_cli_support PUBLIC cxx_std_20)
target_link_libraries(vecto_cli_support PUBLIC vecto_output PRIVATE vecto_output_naming Qt6::Core)
# GAME-043: export-character plans and exports through the application's Game Character export.
target_link_libraries(vecto_cli_support PUBLIC vecto_game_character)

# Deliberately a console executable on Windows, unlike the Vecto desktop target.
add_executable(vecto-cli src/cli/main.cpp src/cli/cli_json.cpp src/cli/cli_render.cpp
  src/cli/cli_character_export.cpp)
target_include_directories(vecto-cli PRIVATE include src "${VECTO_SKIA_ROOT}")
target_compile_features(vecto-cli PRIVATE cxx_std_20)
target_compile_definitions(vecto-cli PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(vecto-cli PRIVATE vecto_cli_support vecto_output_renderer vecto_output_resources
  vecto::color Qt6::Core Qt6::Gui)
add_dependencies(vecto-cli vecto-output-verify)
if(MSVC)
  foreach(_target vecto_cli_support vecto-cli)
    target_compile_options(${_target} PRIVATE /EHsc /W4)
    set_property(TARGET ${_target} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endforeach()
endif()
vecto_deploy_color(vecto-cli)
vecto_deploy_image_io(vecto-cli)
vecto_deploy_video(vecto-cli)

if(WIN32)
  target_link_libraries(vecto-cli PRIVATE shell32)
  set(_cli_offscreen "${VECTO_QT_ROOT}/plugins/platforms/qoffscreen.dll")
else()
  set(_cli_offscreen "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}/platforms/libqoffscreen.so")
endif()
if(NOT EXISTS "${_cli_offscreen}")
  message(FATAL_ERROR "The headless exporter requires the pinned Qt offscreen plugin: ${_cli_offscreen}")
endif()
add_custom_command(TARGET vecto-cli POST_BUILD
  COMMAND "${CMAKE_COMMAND}"
    "-DVECTO_RUNTIME_OUTPUT_DIR=$<TARGET_FILE_DIR:vecto-cli>"
    "-DVECTO_RUNTIME_QT_ROOT=${VECTO_QT_ROOT}"
    "-DVECTO_RUNTIME_VERIFY=$<TARGET_FILE:vecto-output-verify>"
    "-DVECTO_RUNTIME_OFFSCREEN=${_cli_offscreen}"
    "-DVECTO_RUNTIME_WINDOWS=${WIN32}"
    -P "${CMAKE_CURRENT_LIST_DIR}/deploy_cli_runtime.cmake"
  VERBATIM)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set_target_properties(vecto-cli vecto-output-verify PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
  install(TARGETS vecto-cli vecto-output-verify RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  qt_generate_deploy_app_script(TARGET vecto-cli OUTPUT_SCRIPT _vecto_cli_qt_install NO_TRANSLATIONS)
  cmake_language(DEFER CALL qt_finalize_target vecto-cli)
  install(SCRIPT "${_vecto_cli_qt_install}")
  # Runtime-selected QPA plugins are not discovered from the executable's links.
  install(FILES "${_cli_offscreen}" DESTINATION plugins/platforms)
endif()
