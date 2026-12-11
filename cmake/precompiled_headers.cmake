# Precompiled headers for every target that compiles project sources. They hold
# only standard library and Qt headers: editing a project header must never
# invalidate a PCH and rebuild everything. A PCH is valid only for the options it
# was built with (optimization level, -fPIC), so each set of those options builds
# one PCH and every other target reuses it:
#   - plain targets (-O3):            vecto_std_pch, standard library headers
#   - Qt targets (-O3, -fPIC):        vecto_qt_pch, standard headers
#   - Qt desktop targets (-O2):       vecto_desktop_widgets and Vecto own theirs (see CMakeLists.txt);
#                                     the other -O2 targets reuse vecto_qt_ui_pch
# GCC also rejects a PCH in a target that lacks a definition the PCH was built with, so
# the Qt targets reuse one from vecto_qt_pch, which links only Qt6::Core and so has only
# the definitions every Qt target shares. It holds standard headers too: Qt headers read
# the Qt module definitions, which differ between the Qt targets. vecto_qt_ui_pch links
# only Qt6::Widgets, so a definition another library adds to the widgets (such as
# QT_NETWORK_LIB) cannot invalidate the -O2 targets' PCH.
# The standard headers are those at least about two thirds of the objects already
# read (measured 2026-10-08 from ninja deps); <chrono>, <thread>, <filesystem>,
# <format>, <sstream> and <locale> stay out: they are heavy and fewer objects need them.
set(VECTO_STD_PRECOMPILED_HEADERS
  <algorithm> <array> <atomic> <bit> <charconv> <climits> <cmath> <compare> <concepts>
  <cstddef> <cstdint> <cstring> <deque> <exception> <functional> <initializer_list> <ios>
  <limits> <map> <memory> <mutex> <new> <numbers> <optional> <ostream> <span> <stdexcept>
  <stop_token> <string> <string_view> <system_error> <tuple> <type_traits> <typeinfo>
  <unordered_map> <unordered_set> <utility> <variant> <vector>)

function(_vecto_links_qt target result)
  set(_todo ${target})
  set(_seen)
  set(_found FALSE)
  while(_todo)
    list(POP_FRONT _todo _item)
    if(_item IN_LIST _seen OR NOT TARGET ${_item})
      continue()
    endif()
    list(APPEND _seen ${_item})
    if(_item MATCHES "^Qt6::(Core|Gui|Widgets)$")
      set(_found TRUE)
      break()
    endif()
    get_target_property(_aliased ${_item} ALIASED_TARGET)
    if(_aliased)
      list(APPEND _todo ${_aliased})
      continue()
    endif()
    get_target_property(_type ${_item} TYPE)
    foreach(_property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
      if(_type STREQUAL "INTERFACE_LIBRARY" AND _property STREQUAL "LINK_LIBRARIES")
        continue()
      endif()
      get_target_property(_libraries ${_item} ${_property})
      if(_libraries)
        foreach(_library IN LISTS _libraries)
          string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" _library "${_library}")
          if(NOT _library MATCHES "^\\$<")
            list(APPEND _todo ${_library})
          endif()
        endforeach()
      endif()
    endforeach()
  endwhile()
  set(${result} ${_found} PARENT_SCOPE)
endfunction()

function(_vecto_collect_targets directory result)
  get_property(_targets DIRECTORY ${directory} PROPERTY BUILDSYSTEM_TARGETS)
  get_property(_children DIRECTORY ${directory} PROPERTY SUBDIRECTORIES)
  foreach(_child IN LISTS _children)
    _vecto_collect_targets(${_child} _more)
    list(APPEND _targets ${_more})
  endforeach()
  set(${result} ${_targets} PARENT_SCOPE)
endfunction()

function(vecto_apply_precompiled_headers)
  # Built with the model's warning and runtime settings but none of its definitions, so
  # every plain target, including ones that link nothing, can reuse it.
  add_library(vecto_std_pch OBJECT ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/precompiled_header_donor.cpp)
  if(MSVC)
    target_compile_options(vecto_std_pch PRIVATE /W4 /permissive- /EHsc)
    target_compile_definitions(vecto_std_pch PRIVATE _ITERATOR_DEBUG_LEVEL=0)
    set_property(TARGET vecto_std_pch PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  else()
    target_compile_options(vecto_std_pch PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  target_precompile_headers(vecto_std_pch PRIVATE ${VECTO_STD_PRECOMPILED_HEADERS})
  set(_qt_donor "")
  if(TARGET Qt6::Core)
    add_library(vecto_qt_pch OBJECT ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/precompiled_header_donor.cpp)
    target_link_libraries(vecto_qt_pch PRIVATE Qt6::Core)
    target_precompile_headers(vecto_qt_pch PRIVATE ${VECTO_STD_PRECOMPILED_HEADERS})
    set(_qt_donor vecto_qt_pch)
  endif()
  set(_qt_ui_donor "")
  if(TARGET Qt6::Widgets AND DEFINED VECTO_UI_PRECOMPILED_HEADERS)
    add_library(vecto_qt_ui_pch OBJECT ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/precompiled_header_donor.cpp)
    target_link_libraries(vecto_qt_ui_pch PRIVATE Qt6::Widgets)
    target_compile_options(vecto_qt_ui_pch PRIVATE
      "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-O2>")
    target_precompile_headers(vecto_qt_ui_pch PRIVATE ${VECTO_UI_PRECOMPILED_HEADERS})
    set(_qt_ui_donor vecto_qt_ui_pch)
  endif()
  _vecto_collect_targets(${CMAKE_SOURCE_DIR} _targets)
  foreach(_target IN LISTS _targets)
    get_target_property(_type ${_target} TYPE)
    if(NOT _type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$"
       OR _target STREQUAL "vecto_std_pch" OR _target STREQUAL "${_qt_donor}"
       OR _target STREQUAL "${_qt_ui_donor}")
      continue()
    endif()
    get_target_property(_own ${_target} PRECOMPILE_HEADERS)
    get_target_property(_reused ${_target} PRECOMPILE_HEADERS_REUSE_FROM)
    if(_own OR _reused)
      continue()
    endif()
    # Only targets that compile C++ sources of this project (not SDK or generated code).
    get_target_property(_sources ${_target} SOURCES)
    get_target_property(_target_dir ${_target} SOURCE_DIR)
    set(_project_source FALSE)
    foreach(_source IN LISTS _sources)
      if(_source MATCHES "\\.(cpp|cc)$" AND NOT _source MATCHES "^\\$<")
        cmake_path(ABSOLUTE_PATH _source BASE_DIRECTORY "${_target_dir}" NORMALIZE OUTPUT_VARIABLE _path)
        cmake_path(IS_PREFIX CMAKE_SOURCE_DIR "${_path}" NORMALIZE _inside)
        cmake_path(IS_PREFIX CMAKE_BINARY_DIR "${_path}" NORMALIZE _generated)
        if(_inside AND NOT _generated AND NOT _path MATCHES "/third_party/")
          set(_project_source TRUE)
          break()
        endif()
      endif()
    endforeach()
    if(NOT _project_source)
      continue()
    endif()
    get_target_property(_options ${_target} COMPILE_OPTIONS)
    _vecto_links_qt(${_target} _qt)
    if(MSVC)
      # MSVC rejects a reused header whose compile flags differ in any way (warning
      # level, charset, definitions: C4652/C4651/C2855), so each target builds its own.
      target_precompile_headers(${_target} PRIVATE ${VECTO_STD_PRECOMPILED_HEADERS})
    elseif(_options MATCHES "-O2>" AND _qt_ui_donor)
      target_precompile_headers(${_target} REUSE_FROM ${_qt_ui_donor})
    elseif(_qt AND _qt_donor)
      target_precompile_headers(${_target} REUSE_FROM ${_qt_donor})
    elseif(NOT _qt)
      # Libraries that force -fPIC or drop exceptions (the game runtime's rig and core)
      # cannot read the plain header; they are small and compile without one.
      get_target_property(_position_independent ${_target} POSITION_INDEPENDENT_CODE)
      if(NOT _position_independent AND NOT _options MATCHES "-fno-exceptions")
        target_precompile_headers(${_target} REUSE_FROM vecto_std_pch)
      endif()
    endif()
  endforeach()
endfunction()
