# User help is part of the desktop artifact, rebuilt when schemas or prose change.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(vecto-help-catalog tools/help/catalog.cpp tools/help/previews.cpp)
target_link_libraries(vecto-help-catalog PRIVATE vecto::application Qt6::Core)
target_compile_features(vecto-help-catalog PRIVATE cxx_std_20)
set_property(TARGET vecto-help-catalog PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
add_executable(vecto-help-demos tools/help/modifier_demos.cpp tools/help/modifier_demo_recipes.cpp
  tools/help/additional_deformer_recipes.cpp tools/help/modifier_demo_scene.cpp)
target_link_libraries(vecto-help-demos PRIVATE vecto_lottie vecto_svg Qt6::Core)
target_compile_features(vecto-help-demos PRIVATE cxx_std_20)
set_property(TARGET vecto-help-demos PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
# Off until release: the evaluated Lottie modifier examples are slow and
# memory-heavy to export and are not needed for development or pre-push checks.
# tools/regenerate_help.py exports them on demand under a memory cap.
option(VECTO_BUILD_HELP_DEMOS "Export the evaluated modifier examples into the offline help" OFF)
set(_help_demo_arguments)
set(_help_demo_depends)
if(VECTO_BUILD_HELP_DEMOS)
  set(_help_demo_arguments --demos "$<TARGET_FILE:vecto-help-demos>")
  set(_help_demo_depends vecto-help-demos)
else()
  set_property(TARGET vecto-help-demos PROPERTY EXCLUDE_FROM_ALL ON)
endif()

file(GLOB_RECURSE _help_inputs CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/docs/help/*" "${CMAKE_SOURCE_DIR}/tools/help/*.py"
  "${CMAKE_SOURCE_DIR}/tools/help/requirements.txt")
file(GLOB_RECURSE _sdk_help_inputs CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/docs/sdk/*" "${CMAKE_SOURCE_DIR}/python/vecto/src/vecto/*.py"
  "${CMAKE_SOURCE_DIR}/python/vecto/src/vecto/catalog_snapshot.json")
list(FILTER _sdk_help_inputs EXCLUDE REGEX "/__pycache__/")
set(_help_output "${CMAKE_CURRENT_BINARY_DIR}/help-site")
add_custom_command(OUTPUT "${_help_output}/index.html"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/help/build.py"
    --catalog "$<TARGET_FILE:vecto-help-catalog>" --output "${_help_output}"
    --qt-bin "$<TARGET_FILE_DIR:Qt6::Core>"
    ${_help_demo_arguments}
    --player "$<TARGET_PROPERTY:vecto_lottie,VECTO_HELP_PLAYER>"
  DEPENDS vecto-help-catalog ${_help_demo_depends} ${_help_inputs} ${_sdk_help_inputs}
    assets/app/brand/vecto-wordmark.svg
  COMMENT "Generating offline Vecto help" VERBATIM)
add_custom_target(vecto-help
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_FILE_DIR:Vecto>/help"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
    "${_help_output}" "$<TARGET_FILE_DIR:Vecto>/help"
  DEPENDS "${_help_output}/index.html" VERBATIM)
# The help builds only when asked for (`--target vecto-help`): app and test builds reuse
# the help already beside Vecto instead of rebuilding the site on every relink.
# Generator inputs for tools/regenerate_help.py, which adds the examples on demand.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/help-tool-$<CONFIG>.json" CONTENT "{
  \"catalog\": \"$<TARGET_FILE:vecto-help-catalog>\",
  \"demos\": \"$<TARGET_FILE:vecto-help-demos>\",
  \"qt_bin\": \"$<TARGET_FILE_DIR:Qt6::Core>\",
  \"player\": \"$<TARGET_PROPERTY:vecto_lottie,VECTO_HELP_PLAYER>\",
  \"output\": \"${_help_output}\",
  \"app_help\": \"$<TARGET_FILE_DIR:Vecto>/help\"
}
")
if(UNIX AND NOT APPLE)
  install(DIRECTORY "${_help_output}/" DESTINATION "${CMAKE_INSTALL_DATADIR}/vecto/help"
    PATTERN "__pycache__" EXCLUDE)
else()
  install(DIRECTORY "${_help_output}/" DESTINATION "help")
endif()
