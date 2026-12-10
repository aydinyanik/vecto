# Library layers (see the comment above vecto_model in CMakeLists.txt), lowest first,
# with the libraries of each. Three checks keep them layered:
#   - configuring fails when a layer library links, directly or through other targets,
#     a library of a higher layer;
#   - tools/check_layers.py, a build dependency of every layer library, rejects an
#     include of a higher layer's header. Compiled sources belong to the layer of the
#     library that builds them (exported below); every other project file is listed in
#     cmake/layer_headers.txt;
#   - a probe executable per layer library links its whole archive against its link
#     closure, which the first check limits to its own and lower layers, so a call into
#     a higher layer fails to link. Vecto depends on the probes, so building only Vecto
#     builds them too.
set(_vecto_layers
  "model:vecto_model,vecto_runtime_solver,vecto_runtime_core,vecto_runtime_tools,vecto_runtime_rig,vecto_content_hash,vecto_physics_fluid,vecto_physics_response,vecto_color,vecto_image_io,vecto_solid_geometry,vecto_surface_reconstruction"
  "application:vecto_application"
  "renderer:vecto_gltf_raster,vecto_skia_renderer,vecto_product_presenter,vecto_linux_output_context,vecto_skottie_renderer,vecto_solid_dicing,vecto_solid_render")

set(_vecto_layer_lines "")
set(_vecto_layer_libraries "")
set(_vecto_layer_includes "")
set(_rank 0)
foreach(_layer IN LISTS _vecto_layers)
  string(REPLACE ":" ";" _layer "${_layer}")
  list(GET _layer 0 _name)
  list(GET _layer 1 _targets)
  string(REPLACE "," ";" _targets "${_targets}")
  set(_sources "")
  foreach(_target IN LISTS _targets)
    if(TARGET ${_target})
      list(APPEND _sources "$<JOIN:$<TARGET_PROPERTY:${_target},SOURCES>,;>")
      list(APPEND _vecto_layer_includes "$<JOIN:$<TARGET_PROPERTY:${_target},INCLUDE_DIRECTORIES>,;>")
      list(APPEND _vecto_layer_libraries ${_target})
      set(_vecto_layer_rank_${_target} ${_rank})
      set(_vecto_layer_name_${_target} ${_name})
    endif()
  endforeach()
  list(JOIN _sources ";" _sources)
  string(APPEND _vecto_layer_lines "${_name}:${_sources}\n")
  math(EXPR _rank "${_rank} + 1")
endforeach()
# Every other target is above the layers: its sources are the top layer.
function(_vecto_layer_collect_targets directory result)
  get_property(_targets DIRECTORY ${directory} PROPERTY BUILDSYSTEM_TARGETS)
  get_property(_children DIRECTORY ${directory} PROPERTY SUBDIRECTORIES)
  foreach(_child IN LISTS _children)
    _vecto_layer_collect_targets(${_child} _more)
    list(APPEND _targets ${_more})
  endforeach()
  set(${result} ${_targets} PARENT_SCOPE)
endfunction()
_vecto_layer_collect_targets(${CMAKE_SOURCE_DIR} _vecto_all_targets)
set(_sources "")
foreach(_target IN LISTS _vecto_all_targets)
  get_target_property(_type ${_target} TYPE)
  if(_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$"
     AND NOT _target IN_LIST _vecto_layer_libraries)
    list(APPEND _sources "$<JOIN:$<TARGET_PROPERTY:${_target},SOURCES>,;>")
  endif()
endforeach()
list(JOIN _sources ";" _sources)
string(APPEND _vecto_layer_lines "top:${_sources}\n")
list(JOIN _vecto_layer_includes ";" _vecto_layer_includes)
string(APPEND _vecto_layer_lines "include:${_vecto_layer_includes}\n")
# Per configuration: multi-config generators (Visual Studio) evaluate sources per config.
set(_vecto_layer_sources "${CMAKE_BINARY_DIR}/layers/$<CONFIG>/sources.txt")
file(GENERATE OUTPUT "${_vecto_layer_sources}" CONTENT "${_vecto_layer_lines}")

# Walks every link edge, private ones included, as _vecto_links_qt does.
function(_vecto_check_layer_links target)
  set(_todo ${target})
  set(_seen)
  while(_todo)
    list(POP_FRONT _todo _item)
    if(_item IN_LIST _seen OR NOT TARGET ${_item})
      continue()
    endif()
    list(APPEND _seen ${_item})
    get_target_property(_aliased ${_item} ALIASED_TARGET)
    if(_aliased)
      list(APPEND _todo ${_aliased})
      continue()
    endif()
    if(DEFINED _vecto_layer_rank_${_item} AND
       _vecto_layer_rank_${_item} GREATER _vecto_layer_rank_${target})
      message(FATAL_ERROR "${target} (${_vecto_layer_name_${target}} layer) links "
        "${_item} of the higher ${_vecto_layer_name_${_item}} layer (cmake/layers.cmake)")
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
endfunction()

file(GLOB_RECURSE _vecto_layer_inputs CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/include/*" "${CMAKE_SOURCE_DIR}/src/*" "${CMAKE_SOURCE_DIR}/runtime/solver/*"
  "${CMAKE_SOURCE_DIR}/runtime/core/*" "${CMAKE_SOURCE_DIR}/runtime/tools/*"
  "${CMAKE_SOURCE_DIR}/runtime/rig/*")
set(_vecto_layer_stamp "${CMAKE_BINARY_DIR}/layers/$<CONFIG>/check.stamp")
add_custom_command(OUTPUT "${_vecto_layer_stamp}"
  COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/check_layers.py"
    --sources "${_vecto_layer_sources}" --stamp "${_vecto_layer_stamp}"
  DEPENDS tools/check_layers.py cmake/layer_headers.txt "${_vecto_layer_sources}"
    ${_vecto_layer_inputs}
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  VERBATIM)
add_custom_target(vecto_check_layers DEPENDS "${_vecto_layer_stamp}")

add_custom_target(vecto_layer_probes)
foreach(_target IN LISTS _vecto_layer_libraries)
  _vecto_check_layer_links(${_target})
  add_dependencies(${_target} vecto_check_layers)
  string(REPLACE "_" "-" _probe "${_target}-layer-probe")
  add_executable(${_probe} cmake/layer_probe.cpp)
  target_link_libraries(${_probe} PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,${_target}>")
  # The probe has no code of its own: no precompiled header, whose definitions it lacks.
  set_target_properties(${_probe} PROPERTIES DISABLE_PRECOMPILE_HEADERS ON
    INTERPROCEDURAL_OPTIMIZATION OFF)
  if(MSVC)
    set_property(TARGET ${_probe} PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()
  add_dependencies(vecto_layer_probes ${_probe})
endforeach()
if(TARGET Vecto)
  add_dependencies(Vecto vecto_layer_probes)
endif()
