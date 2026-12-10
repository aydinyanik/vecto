# LOTTIE-001: CPU-only output adapter, native report and bundled offline player.
add_library(vecto_lottie STATIC src/application/lottie_geometry.cpp
  src/application/lottie_scope.cpp src/application/lottie_bounds.cpp
  src/application/lottie_planner.cpp src/application/lottie_opacity.cpp src/application/lottie_compositing.cpp
  src/application/lottie_animation.cpp
  src/application/lottie_curves.cpp
  src/application/lottie_paint_animation.cpp src/application/lottie_color_curves.cpp
  src/application/lottie_gradient.cpp src/application/lottie_gradient_mapping.cpp
  src/application/lottie_visibility.cpp
  src/application/lottie_trim.cpp
  src/application/lottie_deformation.cpp src/application/lottie_path_fit.cpp src/application/lottie_reuse.cpp
  src/application/lottie_instances.cpp
  src/application/lottie_topology.cpp src/application/lottie_events.cpp src/application/lottie_frame_paths.cpp
  src/application/lottie_appearance.cpp src/application/lottie_publication.cpp
  src/application/lottie_delivery.cpp src/application/lottie_complexity.cpp
  src/application/lottie_serializer.cpp src/application/lottie_preview.cpp)
target_link_libraries(vecto_lottie PUBLIC vecto_output PRIVATE vecto::image_io)
target_compile_features(vecto_lottie PUBLIC cxx_std_20)
if(WIN32)
  target_link_libraries(vecto_lottie PRIVATE ws2_32)
endif()
if(MSVC)
  target_compile_options(vecto_lottie PRIVATE /EHsc /W4)
  set_property(TARGET vecto_lottie PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
endif()
if(TARGET Vecto)
  include(cmake/skottie.cmake)
  # Download only while provisioning/configuring. Hash-pinned and embedded in the
  # executable, so preview has no network or loose-runtime-file dependency.
  if(DEFINED ENV{VECTO_SDK_CACHE})
    set(_lottie_cache "$ENV{VECTO_SDK_CACHE}")
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_lottie_cache "${CMAKE_SOURCE_DIR}/../.vecto-sdk-cache-linux-x64")
  else()
    set(_lottie_cache "${CMAKE_SOURCE_DIR}/../.vecto-sdk-cache")
  endif()
  set(_lottie_player "${_lottie_cache}/lottie-web/5.13.0/lottie_svg.min.js")
  set(_lottie_hash ac64292815e1d96628a5c412f0b6f71a5134846e43b5b972ab85687bd7b53508)
  if(EXISTS "${_lottie_player}")
    file(SHA256 "${_lottie_player}" _lottie_actual)
    if(NOT _lottie_actual STREQUAL _lottie_hash)
      message(FATAL_ERROR "Cached lottie-web player hash mismatch: ${_lottie_player}")
    endif()
  else()
    file(MAKE_DIRECTORY "${_lottie_cache}/lottie-web/5.13.0")
    file(DOWNLOAD "https://raw.githubusercontent.com/airbnb/lottie-web/v5.13.0/build/player/lottie_svg.min.js"
      "${_lottie_player}" EXPECTED_HASH "SHA256=${_lottie_hash}" TLS_VERIFY ON)
  endif()
  set_source_files_properties("${_lottie_player}" PROPERTIES QT_RESOURCE_ALIAS player.js)
  set_property(TARGET vecto_lottie PROPERTY VECTO_HELP_PLAYER "${_lottie_player}")
  set_source_files_properties(assets/lottie/viewer.html PROPERTIES QT_RESOURCE_ALIAS viewer.html)
  set_source_files_properties(assets/lottie/viewer.js PROPERTIES QT_RESOURCE_ALIAS viewer.js)
  set_source_files_properties(licenses/lottie-web-LICENSE.txt PROPERTIES QT_RESOURCE_ALIAS license.txt)
  # The export window and preview build in cmake/desktop_components.cmake (vecto_lottie_ui).
endif()
