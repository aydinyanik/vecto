cmake_minimum_required(VERSION 3.25)

# The windows-clang-* presets name the compiler as bare "clang-cl". CMake re-resolves a
# bare name against PATH on every regeneration; a build started from a shell without LLVM
# on PATH then looks like a compiler change, and CMake deletes the cache and CMakeFiles/
# (every object file). Pin the absolute path in the same order scripts/vecto.ps1 uses.
foreach(_vecto_lang IN ITEMS C CXX)
  if(CMAKE_${_vecto_lang}_COMPILER STREQUAL "clang-cl")
    find_program(_vecto_clang_cl clang-cl
      PATHS "$ENV{LLVM_ROOT}/bin" "$ENV{ProgramFiles}/LLVM/bin"
      NO_CACHE)
    if(_vecto_clang_cl)
      set(CMAKE_${_vecto_lang}_COMPILER "${_vecto_clang_cl}" CACHE FILEPATH
        "${_vecto_lang} compiler" FORCE)
    endif()
  endif()
endforeach()

project(Vecto VERSION 0.1.4 LANGUAGES CXX)

# Declared before any include: test and benchmark targets outside cmake/tests check it.
option(BUILD_TESTING "Build the tests and benchmarks" ON)
# The public source copy (tools/export_public.py) has no tests, build queue or guard.
set(VECTO_DEVELOPMENT_CHECKOUT OFF)
if(EXISTS "${CMAKE_SOURCE_DIR}/cmake/build_guard.cmake")
  set(VECTO_DEVELOPMENT_CHECKOUT ON)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Warning-free builds are required on every supported compiler. The public copy also
# builds with other compiler versions, whose new warnings must not stop the build.
set(CMAKE_COMPILE_WARNING_AS_ERROR ${VECTO_DEVELOPMENT_CHECKOUT})
include(cmake/windows_clang_tuning.cmake)
# cmake/*.cmake read $ENV{VECTO_SDK_CACHE} directly; Windows backslashes would become
# escape sequences in globs and generated scripts.
if(DEFINED ENV{VECTO_SDK_CACHE})
  file(TO_CMAKE_PATH "$ENV{VECTO_SDK_CACHE}" _vecto_sdk_cache)
  set(ENV{VECTO_SDK_CACHE} "${_vecto_sdk_cache}")
endif()

# Release binaries are distributed: keep the builder's folders out of assert texts.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Not the whole source tree: some tests find their fixtures through __FILE__.
  foreach(_vecto_folder IN ITEMS src include vendor external out)
    add_compile_options(
      "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}/${_vecto_folder}=/vecto/${_vecto_folder}>")
  endforeach()
  if(DEFINED _vecto_sdk_cache)
    add_compile_options(
      "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:-ffile-prefix-map=${_vecto_sdk_cache}=/vecto-sdk>")
  endif()
endif()

option(VECTO_ENABLE_DESKTOP "Discover and build the Qt/Skia desktop boundary when its closure is ready" ON)
option(VECTO_REQUIRE_DESKTOP "Fail configure unless the complete desktop dependency closure is ready" OFF)
set(VECTO_QT_ROOT "" CACHE PATH "Installed Qt 6.8.4 prefix (never a source archive)")
set(VECTO_SKIA_ROOT "" CACHE PATH "Skia source checkout at the locked commit")
set(VECTO_SKIA_LIBRARY "" CACHE FILEPATH "Built monolithic Skia Ganesh library")
set(VECTO_SKIA_ARGS_FILE "" CACHE FILEPATH "GN args used to build VECTO_SKIA_LIBRARY")
set(VECTO_SKIA_SYSTEM_LIBRARIES "" CACHE STRING "Semicolon-separated native/transitive libraries for the locked Skia build")
set(VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES
  Ole32.lib
  OleAut32.lib
  FontSub.lib
  User32.lib
  Usp10.lib
  Gdi32.lib
)
# Windows renders with Ganesh on Vulkan since 2026-11-18 (docs/architecture/windows-vulkan-plan.md).
set(VECTO_SKIA_PLATFORM_DEFINITIONS SK_GANESH SK_VULKAN SK_RELEASE _ITERATOR_DEBUG_LEVEL=0)
if(WIN32)
  # windows.h must never define min/max macros over std::min/std::max in any target.
  add_compile_definitions(NOMINMAX)
  # Nor may it pull in the RPC headers, whose `small`/`hyper` macros break enumerators.
  add_compile_definitions(WIN32_LEAN_AND_MEAN)
  # The main thread gets Linux's 8 MB stack: unoptimized MSVC builds keep every temporary
  # of the large editor commands in its own stack slot and overflow the 1 MB default.
  if(MSVC)
    add_link_options("$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:/STACK:8388608>")
  endif()
endif()
# Every Vecto target links the static release CRT; this default covers targets that do
# not set MSVC_RUNTIME_LIBRARY themselves (otherwise Debug would mix in /MDd objects).
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
include(cmake/linux_sdk.cmake)
include(cmake/linux_fast_build.cmake)

if(VECTO_QT_ROOT)
  list(PREPEND CMAKE_PREFIX_PATH "${VECTO_QT_ROOT}")
endif()

# Library layers, lowest first: vecto_model (document, evaluation and the geometry they
# share), vecto_application (editor commands and services), vecto_skia_renderer and the
# presenter, then the UI. Each links only downward; tools/check_layers.py rejects upward
# includes (cmake/layers.cmake). Document and evaluation are one library because
# document edits need evaluated state: world matrices sample Layout Fields, sampling a
# frame runs node graphs, and erasing a hinge owner resolves its attachment position.
add_library(vecto_content_hash STATIC src/color/sha256.cpp)
target_include_directories(vecto_content_hash PUBLIC include)
if(MSVC)
  target_compile_options(vecto_content_hash PRIVATE /W4 /permissive- /EHsc)
  target_compile_definitions(vecto_content_hash PUBLIC _ITERATOR_DEBUG_LEVEL=0)
  set_property(TARGET vecto_content_hash PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_content_hash PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(vecto_model STATIC
  src/application/playback_cache.cpp
  src/application/gpu_memory_pressure.cpp
  src/application/playback_cache_timing.cpp
  src/application/work_pool.cpp
  src/application/cpu_budget.cpp
  src/application/system_memory.cpp
  src/application/memory_watcher.cpp
  src/application/page_backed_memory.cpp
  src/application/playback_cache_disk.cpp
  src/application/playback_cache_retention.cpp
  src/application/half_plane_codec.cpp
  src/application/fx_bake_store.cpp
  src/evaluation/fx_bake_fingerprint.cpp
  src/evaluation/fx_bake_binding.cpp
  src/application/playback_cache_release.cpp
  src/document/physics_force_document.cpp
  src/document/particles_3d_authored_properties.cpp
  src/document/particle_look_codec.cpp
    src/evaluation/particles_3d_frame.cpp
    src/evaluation/particles_3d_birth_motion.cpp
    src/evaluation/particles_3d_image_source.cpp
    src/evaluation/particles_3d_splat_source.cpp
    src/evaluation/particles_3d_object_branch.cpp
    src/evaluation/particles_3d_object_shapes.cpp
    src/evaluation/particles_3d_form_targets.cpp
    src/evaluation/particles_3d_object_volume.cpp
    src/evaluation/particles_3d_object_color.cpp
    src/evaluation/particles_3d_look_material.cpp
    src/evaluation/particles_3d_object_source.cpp
    src/evaluation/particles_3d_shape_source.cpp
    src/evaluation/particles_3d_forces.cpp
    src/evaluation/particles_3d_operators.cpp
    src/evaluation/particles_3d_surface.cpp
    src/evaluation/particles_3d_surface_grid.cpp
    src/evaluation/particles_3d_surface_rig.cpp
    src/evaluation/particles_3d_fields.cpp
    src/evaluation/particles_3d_trails.cpp
    src/evaluation/particles_3d_history.cpp
    src/evaluation/particles_3d_cache.cpp
  src/document/mask_object_document.cpp
  src/document/mask_object_authored_properties.cpp
  src/document/spline_3d_document.cpp
  src/document/null_display.cpp
  src/document/unrendered_objects.cpp
  src/document/dimension.cpp
  src/document/dimension_conversion.cpp
  src/document/group_geometry_codec.cpp
  src/document/document_view_settings_codec.cpp
  src/document/dimension_authored_properties.cpp
  src/document/null_display_authored_properties.cpp
  src/document/fracture_authored_properties.cpp
  src/document/custom_property_document.cpp
  src/document/audio_fx_properties.cpp
  src/document/audio_fx_codec.cpp
  src/document/custom_property_authored_properties.cpp
  src/document/custom_property_codec.cpp
  src/document/paint_index_authored_properties.cpp
  src/document/physics_constraint_document.cpp
  src/document/physics_document.cpp
  src/document/physics_bake_document.cpp
  src/document/solid_document.cpp
  src/document/solid_authored_properties.cpp
  src/document/parametric_3d.cpp
  src/document/parametric_3d_authored_properties.cpp
  src/document/plane_document.cpp
  src/document/plane_authored_properties.cpp
  src/document/automata_authored_properties.cpp
  src/document/automata_intent.cpp
  src/evaluation/automata_simulation.cpp
  src/evaluation/automata_field_response.cpp
  src/evaluation/automata_evaluator.cpp
  src/evaluation/automata_population.cpp
  src/document/area_light_authored_properties.cpp
  src/document/layer_3d_authored_properties.cpp
  src/document/layer_3d_document.cpp
  src/document/layer_3d_export.cpp
  src/document/layer_3d_export_codec.cpp
  src/document/object_constraint_document.cpp
  src/document/object_constraint_authored_properties.cpp
  src/document/rig_poses.cpp
  src/document/rig_pose_codec.cpp
  src/document/instance_override_codec.cpp
  src/document/rig_mirror.cpp
  src/document/rig_symmetry.cpp
  src/document/solid_lighting_document.cpp
  src/evaluation/catcher_outline.cpp
  src/evaluation/solid_scene.cpp
  src/evaluation/frame_occurrence.cpp
  src/evaluation/layer_3d_scene.cpp
  src/evaluation/layer_3d_support.cpp
  src/evaluation/layer_3d_evaluation.cpp
  src/evaluation/layer_3d_revisions.cpp
  src/evaluation/layer_3d_occurrences.cpp
  src/evaluation/generated_occurrences.cpp
  src/evaluation/cloner_time_offset.cpp
  src/evaluation/layer_3d_capture.cpp
  src/document/instance_master_document.cpp
  src/document/instance_overrides.cpp
  src/document/node_overlay.cpp
  src/document/animation_document.cpp
  src/document/animation_clip_authored_properties.cpp
  src/document/animation_clip_document.cpp
  src/document/animation_source_events.cpp
  src/document/animation_clip_sheets.cpp
  src/document/animation_clip_binding.cpp
  src/document/rig_name_match.cpp
  src/document/character_definition.cpp
  src/document/character_draw_order.cpp  # GAME-035
  src/document/retarget_map.cpp
  src/document/retarget_map_document.cpp
  src/document/retarget_playback.cpp
  src/document/character_definition_codec.cpp
  src/document/game_character_skins.cpp  # GAME-032
  src/document/character_suggest.cpp
  src/document/character_template.cpp
  src/document/character_template_suggest.cpp
  src/document/character_template_codec.cpp
  src/document/rig_name_words.cpp
  src/document/animation_clip_timing.cpp
  src/document/animation_clips.cpp
  src/document/animation_layer_authored_properties.cpp
  src/document/animation_layer_document.cpp
  src/document/animation_layer_merge.cpp
  src/document/animation_layers.cpp
  src/document/authored_properties.cpp
  src/document/node_graph_operations.cpp
  src/evaluation/node_graph_operation.cpp
  src/evaluation/node_graph_vector_math.cpp
  src/document/node_presets.cpp
  src/document/node_preset_definitions.cpp
  src/evaluation/node_graph_clip_timing.cpp
  src/evaluation/node_graph_roll.cpp
  src/document/node_graph_strings.cpp
  src/evaluation/node_graph_string_operation.cpp
  src/document/node_graph_parameters.cpp
  src/document/node_graph_parameter_properties.cpp
  src/document/node_graph_groups.cpp
  src/document/node_graph_group_expansion.cpp
  src/document/node_graph_group_edit.cpp
  src/document/node_graph_primitives.cpp
  src/evaluation/node_graph_primitive_evaluation.cpp
  src/document/node_graph_native.cpp
  src/document/graph_node_handles.cpp
  src/evaluation/node_graph_native_evaluation.cpp
  src/evaluation/node_graph_set_appearance.cpp
  src/document/node_graph_modifiers.cpp
  src/evaluation/node_graph_modifier_evaluation.cpp
  src/evaluation/node_graph_modifier_references.cpp
  src/evaluation/node_graph_image_trace.cpp
  src/evaluation/node_graph_trail.cpp
  src/evaluation/node_graph_item_modifiers.cpp
  src/evaluation/node_graph_halftone.cpp
  src/evaluation/node_graph_strand_modifiers.cpp
  src/evaluation/node_graph_deformer_inputs.cpp
  src/evaluation/graph_attribute_transfer.cpp
  src/document/node_graph_particles.cpp
  src/document/node_graph_shader.cpp
  src/document/texture_sequence.cpp
  src/document/node_graph_references.cpp
  src/document/node_graph_properties.cpp
  src/document/node_graph_tag_properties.cpp
  src/document/property_link.cpp
  src/application/property_definitions.cpp
  src/application/parametric_3d_property_definitions.cpp
  src/application/cloner_property_presentation.cpp
  src/application/generate_property_presentation.cpp
  src/application/effector_field_property_presentation.cpp
  src/application/panel_property_presentation.cpp
  src/application/generate_property_eligibility.cpp
  src/application/deformer_property_eligibility.cpp
  src/application/effector_property_eligibility.cpp
    src/document/node_graph_copy.cpp
  src/document/visibility_ranges.cpp
  src/document/animation_curve_document.cpp
  src/document/animation_track_settings.cpp
  src/document/animation_curve_insertion.cpp
  src/document/appearance_document.cpp
  src/document/blend_mode.cpp
  src/document/boolean_document.cpp
  src/document/bend_document.cpp
  src/document/blend_document.cpp
  src/document/cloner_intent.cpp
  src/document/effector_field_intent.cpp
  src/document/text_effector.cpp
  src/document/effector_field_document.cpp
  src/document/image_document.cpp src/document/image_pixels.cpp src/document/compact_image_pixels.cpp src/document/cryptomatte.cpp
  src/document/speed_integral.cpp
  src/document/video_time_map.cpp
  src/document/video_retime_frames.cpp
  src/document/paint_layer.cpp
  src/document/paint_layer_document.cpp
  src/document/drawing_sheet.cpp
  src/document/drawing_sheet_copy.cpp
  src/document/drawing_sheet_timing.cpp
  src/document/drawing_tween.cpp
  src/document/drawing_library.cpp
  src/document/bone_document.cpp
  src/document/rig_binding_weights.cpp
  src/document/document.cpp
  src/document/document_index.cpp
  src/document/document_hierarchy.cpp
  src/document/document_state.cpp
  src/document/artboard_grid.cpp
  src/document/document_change_log.cpp
  src/document/swatch_document.cpp
  src/document/swatch_queries.cpp
  src/document/swatch_gradient.cpp
  src/document/swatch_ase.cpp
  src/document/swatch_presets.cpp
  src/document/swatch_presets_games.cpp
  src/document/swatch_presets_themes.cpp
  src/document/swatch_presets_print.cpp
  src/document/swatch_presets_transparent.cpp
  src/document/swatch_presets_uigradients.cpp
  src/document/swatch_transfer.cpp
  src/document/output_preset_document.cpp
  src/document/document_validation.cpp
  src/document/document_copy.cpp
  src/document/document_legacy.cpp
  src/document/document_parameters.cpp
  src/document/layout_document.cpp
  src/document/layout_measurement.cpp
  src/document/layout_allocation.cpp
  src/document/color.cpp
  src/document/cmyk_conversion.cpp
  src/document/document_types.cpp
  src/document/rect_geometry.cpp
    src/document/effect_document.cpp
    src/document/fx_branch_source.cpp
    src/document/effect_field_sources.cpp
    src/document/spectral_refraction.cpp
    src/document/spectral_refraction_edit.cpp
    src/document/spectral_refraction_codec.cpp
    src/document/spectral_refraction_authored_properties.cpp
    src/document/color_adjustments.cpp
    src/document/shadows_highlights.cpp
    src/document/delta_keyer.cpp
    src/document/hsv_curves.cpp
    src/document/auto_gain.cpp
    src/document/color_range_field.cpp
    src/document/effect_catalog.cpp
    src/document/invert_colors.cpp
    src/document/threshold.cpp
    src/document/ocio_effect.cpp
    src/document/effect_names.cpp
    src/document/fx_graph.cpp
    src/document/fx_graph_repeat.cpp
    src/document/fx_graph_groups.cpp
    src/document/graph_effects.cpp
    src/document/graph_node_fields.cpp
    src/document/graph_image_outputs.cpp
    src/document/material_object.cpp
    src/document/material_object_surface.cpp
    src/document/lens_blur_presets.cpp
  src/document/generate_modifier_document.cpp
  src/document/growth_intent.cpp
  src/document/material_document.cpp
  src/document/noise.cpp
  src/document/noise_tiling.cpp
  src/document/object_compositing_document.cpp
  src/document/object_output_document.cpp
  src/document/object_capabilities.cpp
  src/document/path_gradient_document.cpp
  src/document/path_document.cpp
  src/document/path_primitive_document.cpp
  src/document/path_point_binding.cpp
  src/document/point_cloud_document.cpp
  src/document/point_generator_document.cpp
  src/document/primitive_document.cpp
  src/document/primitive_properties.cpp
  src/document/primitive_field_targets.cpp
  src/document/field_point_modes.cpp
  src/document/modifier_input.cpp
  src/document/text_intent.cpp
  src/evaluation/procedural_material_evaluator.cpp
  src/evaluation/scalar_noise_evaluator.cpp
  src/evaluation/turbulence_curl.cpp
  src/evaluation/recording_motion.cpp
  src/geometry/primitive_frame.cpp
  src/geometry/rounded_polyline_geometry.cpp
  src/geometry/star_geometry.cpp src/geometry/primitive_parts.cpp
  src/tools/point_cloud.cpp
)
target_include_directories(vecto_model PUBLIC include)
target_compile_features(vecto_model PUBLIC cxx_std_20)

if(MSVC)
  # The authored-property tables are built at compile time; MSVC's default constexpr
  # step limit (about one million) is far below GCC's and Clang's.
  target_compile_options(vecto_model PRIVATE /W4 /permissive- /EHsc /bigobj)
  # clang-cl has no /Zc:preprocessor (its preprocessor is always conforming) and
  # spells the constexpr step limit as a clang option.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(vecto_model PRIVATE /clang:-fconstexpr-steps=100000000)
  else()
    target_compile_options(vecto_model PRIVATE /Zc:preprocessor /constexpr:steps100000000)
  endif()
  target_compile_definitions(vecto_model PUBLIC _ITERATOR_DEBUG_LEVEL=0)
  set_property(TARGET vecto_model PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_model PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_library(vecto::model ALIAS vecto_model)

set(VECTO_QT_READY FALSE)
set(VECTO_QT_STATUS "Qt 6.8.4 installed development package was not found")
set(VECTO_SKIA_READY FALSE)
set(VECTO_SKIA_STATUS "Skia Ganesh library and audited GN args were not provided")

if(VECTO_ENABLE_DESKTOP)
  set(_qt_provenance_ready TRUE)
  # Compares hashes of this workstation's own Qt build, so no other build can match.
  if(WIN32 AND VECTO_DEVELOPMENT_CHECKOUT)
    execute_process(
      COMMAND python "${CMAKE_SOURCE_DIR}/packaging/windows/audit_qt_development.py"
        --qt-root "${VECTO_QT_ROOT}"
      RESULT_VARIABLE _qt_provenance_result
      OUTPUT_QUIET
      ERROR_QUIET
    )
    set(_qt_provenance_ready FALSE)
    if(_qt_provenance_result EQUAL 0)
      set(_qt_provenance_ready TRUE)
    endif()
  endif()
  if(_qt_provenance_ready)
    find_package(Qt6 6.8.4 EXACT QUIET COMPONENTS Core Gui Widgets Network)
  endif()
  if(Qt6_FOUND)
    cmake_path(IS_PREFIX VECTO_QT_ROOT "${Qt6_DIR}" NORMALIZE _qt_from_locked_root)
    set(_qt_config_header "${VECTO_QT_ROOT}/include/QtCore/qconfig.h")
    set(_qt_build_config "${VECTO_QT_ROOT}/mkspecs/qconfig.pri")
    set(_qt_binary_matches_lock FALSE)
    if(EXISTS "${_qt_config_header}" AND EXISTS "${_qt_build_config}")
      file(READ "${_qt_config_header}" _qt_config_header_contents)
      file(READ "${_qt_build_config}" _qt_build_config_contents)
      if(_qt_config_header_contents MATCHES "QT_VERSION_STR[ \t]+\"6\\.8\\.4\"" AND
         _qt_config_header_contents MATCHES "QT_FEATURE_shared[ \t]+1" AND
         _qt_build_config_contents MATCHES "QT_ARCH[ \t]*=[ \t]*x86_64" AND
          _qt_build_config_contents MATCHES "QT_CONFIG[^\n]*shared[^\n]*release" AND
          (NOT WIN32 OR _qt_build_config_contents MATCHES "QT_MSVC_MAJOR_VERSION[ \t]*=[ \t]*19"))
        set(_qt_binary_matches_lock TRUE)
      endif()
    endif()
    if(VECTO_QT_ROOT AND _qt_from_locked_root AND _qt_provenance_ready AND
       _qt_binary_matches_lock AND
       EXISTS "${VECTO_QT_ROOT}/LICENSES/LGPL-3.0-only.txt")
      set(VECTO_QT_READY TRUE)
      set(VECTO_QT_STATUS "Locked Qt 6.8.4 Community/open-source shared Release MSVC x64 Core/Gui/Widgets package found")
      if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(VECTO_QT_STATUS "Locked Qt 6.8.4 shared Release Linux x64 Core/Gui/Widgets package found")
      endif()
      add_library(vecto_qt_boundary STATIC src/ui/qt_boundary.cpp)
      add_library(vecto::qt_boundary ALIAS vecto_qt_boundary)
      target_include_directories(vecto_qt_boundary PUBLIC include)
      target_link_libraries(vecto_qt_boundary PUBLIC vecto::model PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
      target_compile_features(vecto_qt_boundary PUBLIC cxx_std_20)
    else()
      set(VECTO_QT_STATUS "Qt was found, but it is not the verified open-source shared Release MSVC x64 VECTO_QT_ROOT")
    endif()
  endif()

  set(_skia_header "${VECTO_SKIA_ROOT}/include/core/SkCanvas.h")
  if(EXISTS "${_skia_header}" AND EXISTS "${VECTO_SKIA_LIBRARY}" AND
     EXISTS "${VECTO_SKIA_ARGS_FILE}" AND VECTO_SKIA_SYSTEM_LIBRARIES)
    file(READ "${VECTO_SKIA_ARGS_FILE}" _skia_args)
    file(SHA256 "${VECTO_SKIA_ARGS_FILE}" _skia_args_sha256)
    file(SHA256 "${VECTO_SKIA_LIBRARY}" _skia_library_sha256)
    set(_skia_backend_ready FALSE)
    set(_skia_system_closure_ready FALSE)
    if(WIN32 AND _skia_args MATCHES "skia_use_vulkan[ ]*=[ ]*true")
      # tools/setup_skia_windows.py records the library and args digests in its receipt.
      get_filename_component(_skia_build_dir "${VECTO_SKIA_LIBRARY}" DIRECTORY)
      set(_skia_receipt "${_skia_build_dir}/vecto-skia-sdk.json")
      if(EXISTS "${_skia_receipt}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_skia_receipt}")
        file(READ "${_skia_receipt}" _skia_receipt_json)
        string(JSON _skia_receipt_library GET "${_skia_receipt_json}" files skia.lib)
        string(JSON _skia_receipt_args GET "${_skia_receipt_json}" files args.gn)
        if(_skia_library_sha256 STREQUAL _skia_receipt_library AND
           _skia_args_sha256 STREQUAL _skia_receipt_args)
          set(_skia_backend_ready TRUE)
        endif()
      endif()
      if("${VECTO_SKIA_SYSTEM_LIBRARIES}" STREQUAL "${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES}")
        set(_skia_system_closure_ready TRUE)
      endif()
    elseif(APPLE AND _skia_args MATCHES "skia_use_metal[ ]*=[ ]*true")
      set(_skia_backend_ready TRUE)
      set(_skia_system_closure_ready TRUE)
    elseif(UNIX AND _skia_args MATCHES "skia_use_vulkan[ ]*=[ ]*true")
      set(_skia_backend_ready TRUE)
      set(_skia_system_closure_ready TRUE)
    endif()
    if(_skia_args MATCHES "skia_enable_ganesh[ ]*=[ ]*true" AND
       _skia_args MATCHES "skia_enable_graphite[ ]*=[ ]*false" AND
       _skia_args MATCHES "is_debug[ ]*=[ ]*false" AND
       _skia_args MATCHES "is_official_build[ ]*=[ ]*true" AND
       _skia_args MATCHES "target_cpu[ ]*=[ ]*\"x64\"" AND
       _skia_backend_ready AND _skia_system_closure_ready)
      execute_process(
        COMMAND git -C "${VECTO_SKIA_ROOT}" rev-parse HEAD
        OUTPUT_VARIABLE _skia_commit
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
      )
      execute_process(
        COMMAND git -C "${VECTO_SKIA_ROOT}" rev-parse HEAD^{tree}
        OUTPUT_VARIABLE _skia_tree
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
      )
      if(_skia_commit STREQUAL "b6d106297ff9ef2ff8094033695d045e87775581" AND
         _skia_tree STREQUAL "ebda593db777cb023f1ce9a3b0a193a29ffd0e5b")
        set(VECTO_SKIA_READY TRUE)
        set(VECTO_SKIA_STATUS "Pinned patched MSVC x64 Release Ganesh/Vulkan binary accepted; vecto-skia-link-smoke proves API and native link closure")
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
          set(VECTO_SKIA_STATUS "Pinned Linux x64 Release Ganesh/Vulkan library found; native link smoke required")
        endif()
        add_library(vecto_skia_binary UNKNOWN IMPORTED)
        set_target_properties(vecto_skia_binary PROPERTIES
          IMPORTED_LOCATION "${VECTO_SKIA_LIBRARY}"
          INTERFACE_INCLUDE_DIRECTORIES "${VECTO_SKIA_ROOT}")
        target_compile_definitions(vecto_skia_binary INTERFACE ${VECTO_SKIA_PLATFORM_DEFINITIONS})
        if(WIN32)
          # Ganesh/Vulkan headers include <vulkan/vulkan_core.h>; the LunarG SDK supplies it.
          find_package(Vulkan REQUIRED)
          target_link_libraries(vecto_skia_binary INTERFACE Vulkan::Headers)
          # The MSVC build leaves skcms in its own archive beside skia.lib.
          get_filename_component(_skia_build_dir "${VECTO_SKIA_LIBRARY}" DIRECTORY)
          if(EXISTS "${_skia_build_dir}/skcms.lib")
            target_link_libraries(vecto_skia_binary INTERFACE "${_skia_build_dir}/skcms.lib")
          endif()
        endif()
        add_executable(vecto-skia-link-smoke src/render/skia_link_smoke.cpp)
        target_include_directories(vecto-skia-link-smoke PRIVATE "${VECTO_SKIA_ROOT}")
        target_link_libraries(vecto-skia-link-smoke PRIVATE vecto_skia_binary ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES})
        target_compile_definitions(vecto-skia-link-smoke PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS})
        target_compile_features(vecto-skia-link-smoke PRIVATE cxx_std_20)
        if(MSVC)
          target_compile_options(vecto-skia-link-smoke PRIVATE /EHsc /W4)
          set_property(TARGET vecto-skia-link-smoke PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
        endif()
      else()
        set(VECTO_SKIA_STATUS "Skia checkout does not match the locked commit and tree")
      endif()
    else()
      set(VECTO_SKIA_STATUS "Skia binary, GN args, configuration, hash, or explicit platform link closure does not match the audited build")
    endif()
  endif()
endif()

# WNC-000 proved the retired Direct3D 12 / DirectComposition presenter. Windows now
# presents through the shared Vulkan presenter, so the proof target is not built.
set(VECTO_WNC_PROOF_READY FALSE)
set(VECTO_WNC_PROOF_STATUS "Retired with the Direct3D 12 presenter; Windows presents through Vulkan")

include(cmake/region_triangulation.cmake)
include(cmake/physics.cmake)
include(cmake/lcms2.cmake)
include(cmake/zstd.cmake)
target_link_libraries(vecto_model PRIVATE vecto_zstd vecto_content_hash)
target_sources(vecto_model PRIVATE src/document/project_storage.cpp src/document/project_zip.cpp
  src/document/project_paint.cpp src/document/project_thumbnail.cpp)
include(cmake/color.cmake)
include(cmake/image_io.cmake)
include(cmake/slice000_targets.cmake)
include(cmake/explorer_thumbnails.cmake)
include(cmake/automation.cmake)
add_subdirectory(runtime/solver)
# GAME-007: the character runtime core and its tool library (export binary and conformance).
add_subdirectory(runtime/core)
add_subdirectory(runtime/tools)
include(cmake/puppet.cmake)
include(cmake/color_panel.cmake)
if(TARGET vecto_interface_settings)
  include(cmake/desktop_widgets.cmake)
endif()
include(cmake/output.cmake)
include(cmake/alembic.cmake)
include(cmake/motion_tracking.cmake)
include(cmake/data_sources.cmake)
include(cmake/solid.cmake)
include(cmake/surface_reconstruction.cmake)
include(cmake/svg.cmake)
include(cmake/lottie.cmake)
include(cmake/game_character_sources.cmake)
include(cmake/output_resources.cmake)
include(cmake/cli.cmake)
include(cmake/linux_runtime_install.cmake)

set(VECTO_DESKTOP_READY FALSE)
if(TARGET Vecto)
  include(cmake/audio_preview.cmake)
  include(cmake/desktop_components.cmake)
  include(cmake/brush_thumbnails.cmake)
  vecto_add_brush_thumbnails(Vecto)
  # Cache only stable SDK headers: editing application headers must not invalidate
  # the PCH and force every desktop source to rebuild. Keep it private to the UI:
  # the desktop sources and the widget library, in every configuration.
  set(VECTO_UI_PRECOMPILED_HEADERS
    <QtCore/QtCore> <QtGui/QtGui> <QtWidgets/QtWidgets>
    <algorithm> <array> <cmath> <filesystem> <functional> <map> <memory>
    <optional> <string> <string_view> <unordered_map> <variant> <vector>)
  target_precompile_headers(Vecto PRIVATE ${VECTO_UI_PRECOMPILED_HEADERS})
  if(TARGET vecto_desktop_widgets)
    target_precompile_headers(vecto_desktop_widgets PRIVATE ${VECTO_UI_PRECOMPILED_HEADERS})
  endif()
  # GCC's default Release -O3 is costly for the header-heavy desktop shell.
  # Retain optimized UI code without its extra inlining/loop transformations;
  # separately compiled document, evaluator and renderer targets retain -O3.
  target_compile_options(Vecto PRIVATE
    "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-O2>"
  )
  set(VECTO_DESKTOP_READY TRUE)
  set(VECTO_DESKTOP_STATUS "Slice 000 Qt Widgets shell and application-owned Skia Ganesh composition target are buildable")
elseif(VECTO_QT_READY AND VECTO_SKIA_READY)
  set(VECTO_DESKTOP_STATUS "Dependency boundaries are link-ready, but the Windows native-composition proof target is unavailable")
else()
  set(VECTO_DESKTOP_STATUS "Qt and Skia dependency boundaries are not both link-ready; native composition is also not implemented")
endif()

if(VECTO_REQUIRE_DESKTOP AND NOT VECTO_DESKTOP_READY)
  message(FATAL_ERROR "Desktop preflight failed. Desktop: ${VECTO_DESKTOP_STATUS}. Qt: ${VECTO_QT_STATUS}. Skia: ${VECTO_SKIA_STATUS}.")
endif()

message(STATUS "Vecto Qt boundary: ${VECTO_QT_STATUS}")
message(STATUS "Vecto Skia boundary: ${VECTO_SKIA_STATUS}")
message(STATUS "Vecto WNC-000 proof: ${VECTO_WNC_PROOF_STATUS}")
message(STATUS "Vecto desktop target: ${VECTO_DESKTOP_STATUS}")
configure_file(cmake/dependency-status.json.in vecto-dependency-status.json @ONLY)

include(CTest)
if(BUILD_TESTING)
  include(cmake/tests/helpers.cmake)
  include(cmake/tests/media.cmake)
  include(cmake/tests/motion_tracking.cmake)
  include(cmake/tests/data_sources.cmake)
  include(cmake/tests/editor.cmake)
  include(cmake/tests/ui.cmake)
  include(cmake/tests/effects.cmake)
  include(cmake/tests/physics.cmake)
  include(cmake/tests/solid.cmake)
  include(cmake/tests/generators.cmake)
  include(cmake/tests/run_policy.cmake)
endif()

if(TARGET vecto_desktop_widgets)
  vecto_link_desktop_widget_consumers()
endif()
if(TARGET Vecto)
  include(cmake/desktop_harness.cmake)
endif()

option(VECTO_BUILD_GLTF_NATIVE_PROBE "Build the fixed-fixture native glTF technical gate" OFF)
include(cmake/gltf_renderer.cmake)
if(VECTO_BUILD_GLTF_NATIVE_PROBE)
  if(NOT TARGET vecto_product_presenter OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Native glTF proof requires the provisioned Linux desktop")
  endif()
  set(VECTO_PROBE_REAL_PAINT ON CACHE BOOL "Use real production paint" FORCE)
  add_subdirectory(tools/gltf_probe)
endif()

include(cmake/layers.cmake)

# Last: every target exists now. See cmake/precompiled_headers.cmake.
include(cmake/precompiled_headers.cmake)
vecto_apply_precompiled_headers()
if(VECTO_DEVELOPMENT_CHECKOUT)
  include(cmake/build_guard.cmake)
  vecto_require_build_queue()
endif()
