# The Vecto window compiles once, into the vecto_desktop_app object library. Vecto and
# vecto-desktop-harness link it and compile only their entry point, desktop_main.cpp,
# the one window source that reads VECTO_DESKTOP_HARNESS; the harness adds the smoke,
# stress, demo and diagnostic sources. Included after every Vecto target_* call, so the
# library takes the application's final sources, libraries, flags and precompiled
# headers instead of repeating each platform and feature hook.
set(_vecto_entry_source src/ui/windows/desktop_main.cpp)
get_target_property(_vecto_sources Vecto SOURCES)
set(_vecto_app_sources)
set(_vecto_executable_sources)
foreach(_source IN LISTS _vecto_sources)
  # Other object libraries' objects and the Windows resource script stay with each executable.
  if(_source STREQUAL _vecto_entry_source OR _source MATCHES "^\\$<TARGET_OBJECTS:" OR _source MATCHES "\\.rc$")
    list(APPEND _vecto_executable_sources "${_source}")
  else()
    list(APPEND _vecto_app_sources "${_source}")
  endif()
endforeach()
add_library(vecto_desktop_app OBJECT ${_vecto_app_sources})
foreach(_property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES
    LINK_LIBRARIES PRECOMPILE_HEADERS MSVC_RUNTIME_LIBRARY)
  get_target_property(_vecto_value Vecto ${_property})
  if(_vecto_value)
    set_property(TARGET vecto_desktop_app PROPERTY ${_property} "${_vecto_value}")
  endif()
endforeach()
set_property(TARGET Vecto PROPERTY SOURCES ${_vecto_executable_sources})
target_link_libraries(Vecto PRIVATE vecto_desktop_app)
# Same options and definitions as the library, so Vecto reuses its precompiled header.
set_property(TARGET Vecto PROPERTY PRECOMPILE_HEADERS)
if(MSVC)
  # Linking the object library already brings its cmake_pch.obj; reusing the header would
  # pass that object a second time (LNK4042). Vecto compiles only its entry point.
  get_target_property(_vecto_app_pch vecto_desktop_app PRECOMPILE_HEADERS)
  if(_vecto_app_pch)
    set_property(TARGET Vecto PROPERTY PRECOMPILE_HEADERS "${_vecto_app_pch}")
  endif()
else()
  target_precompile_headers(Vecto REUSE_FROM vecto_desktop_app)
endif()

if(NOT BUILD_TESTING)
  return()
endif()
add_executable(vecto-desktop-harness ${_vecto_executable_sources} ${VECTO_DESKTOP_HARNESS_SOURCES})
foreach(_property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS COMPILE_FEATURES
    LINK_LIBRARIES LINK_OPTIONS LINK_DIRECTORIES MSVC_RUNTIME_LIBRARY BUILD_RPATH)
  get_target_property(_vecto_value Vecto ${_property})
  if(_vecto_value)
    set_property(TARGET vecto-desktop-harness PROPERTY ${_property} "${_vecto_value}")
  endif()
endforeach()
# Native input regressions enter through Qt's platform queue, as tablet input does.
# WidgetsPrivate: smokes force Qt's active window when the OS refuses foreground focus.
target_link_libraries(vecto-desktop-harness PRIVATE Qt6::GuiPrivate Qt6::WidgetsPrivate)
# Its own precompiled header: MSVC warns when a reused one lacks VECTO_DESKTOP_HARNESS.
get_target_property(_vecto_value vecto_desktop_app PRECOMPILE_HEADERS)
if(_vecto_value)
  set_property(TARGET vecto-desktop-harness PROPERTY PRECOMPILE_HEADERS "${_vecto_value}")
endif()
target_compile_definitions(vecto-desktop-harness PRIVATE VECTO_DESKTOP_HARNESS)
if(MSVC)
  set_source_files_properties(${VECTO_DESKTOP_HARNESS_SOURCES} PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()
# Vecto's post-build steps deploy the runtime, plugins and qt.conf into the shared
# output directory the harness runs from.
add_dependencies(vecto-desktop-harness Vecto)
