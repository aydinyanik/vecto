if(NOT DEFINED VECTO_RUNTIME_OUTPUT_DIR OR VECTO_RUNTIME_OUTPUT_DIR STREQUAL "")
  message(FATAL_ERROR "VECTO_RUNTIME_OUTPUT_DIR is required")
endif()
if(NOT DEFINED VECTO_RUNTIME_QT_ROOT OR VECTO_RUNTIME_QT_ROOT STREQUAL "")
  message(FATAL_ERROR "VECTO_RUNTIME_QT_ROOT is required")
endif()

set(_vecto_runtime_files
  "bin/Qt6Core.dll"
  "bin/Qt6Gui.dll"
)
if(VECTO_RUNTIME_HEADLESS_ONLY)
  list(APPEND _vecto_runtime_files "plugins/platforms/qoffscreen.dll")
else()
  # Qt Network (with the Schannel TLS backend for HTTPS) serves Vecto's downloads.
  list(APPEND _vecto_runtime_files "bin/Qt6Widgets.dll" "plugins/platforms/qwindows.dll"
    "plugins/styles/qmodernwindowsstyle.dll" "bin/Qt6Network.dll" "plugins/tls/qschannelbackend.dll")
endif()

foreach(_relative IN LISTS _vecto_runtime_files)
  set(_source "${VECTO_RUNTIME_QT_ROOT}/${_relative}")
  if(NOT EXISTS "${_source}")
    message(FATAL_ERROR "Required Qt runtime artifact is missing: ${_source}")
  endif()
  if(_relative MATCHES "^bin/(.+)$")
    set(_destination "${VECTO_RUNTIME_OUTPUT_DIR}/${CMAKE_MATCH_1}")
  elseif(_relative MATCHES "^plugins/(.+)$")
    set(_destination "${VECTO_RUNTIME_OUTPUT_DIR}/${CMAKE_MATCH_1}")
  else()
    message(FATAL_ERROR "Unsupported Qt runtime layout entry: ${_relative}")
  endif()
  get_filename_component(_destination_dir "${_destination}" DIRECTORY)
  file(MAKE_DIRECTORY "${_destination_dir}")
  file(COPY_FILE "${_source}" "${_destination}" ONLY_IF_DIFFERENT)
endforeach()
# The statically linked physics engine retains its upstream license beside the app.
file(MAKE_DIRECTORY "${VECTO_RUNTIME_OUTPUT_DIR}/licenses")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/../licenses/Box2D-MIT.txt"
          "${CMAKE_CURRENT_LIST_DIR}/../licenses/Mapbox-earcut-ISC.txt"
          "${CMAKE_CURRENT_LIST_DIR}/../licenses/hatviz-BSD-3-Clause.txt"
     DESTINATION "${VECTO_RUNTIME_OUTPUT_DIR}/licenses")
