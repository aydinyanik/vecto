find_program(VECTO_CARGO_EXECUTABLE cargo REQUIRED)
find_program(VECTO_PYTHON_EXECUTABLE python REQUIRED)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(VECTO_RUST_TARGET_TRIPLE "x86_64-pc-windows-msvc")
elseif(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64)$")
  set(VECTO_RUST_TARGET_TRIPLE "aarch64-apple-darwin")
elseif(APPLE)
  set(VECTO_RUST_TARGET_TRIPLE "x86_64-apple-darwin")
else()
  set(VECTO_RUST_TARGET_TRIPLE "x86_64-unknown-linux-gnu")
endif()
if(WIN32)
  set(VECTO_TEXT_RUST_LIBRARY "${CMAKE_BINARY_DIR}/cargo/${VECTO_RUST_TARGET_TRIPLE}/release/vecto_text_bridge.lib")
else()
  set(VECTO_TEXT_RUST_LIBRARY "${CMAKE_BINARY_DIR}/cargo/${VECTO_RUST_TARGET_TRIPLE}/release/libvecto_text_bridge.a")
endif()
# Cargo occupies one outer build slot; standalone bridge builds use all logical cores.
add_custom_command(
  OUTPUT "${VECTO_TEXT_RUST_LIBRARY}"
  COMMAND "${VECTO_PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/build_text_bridge.py"
    --root "${CMAKE_SOURCE_DIR}" --target-dir "${CMAKE_BINARY_DIR}/cargo"
    --target "${VECTO_RUST_TARGET_TRIPLE}" --jobs 1
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  DEPENDS Cargo.toml Cargo.lock rust-toolchain.toml
    rust/text_bridge/Cargo.toml rust/text_bridge/src/lib.rs
    rust/text_bridge/src/asset_inflate.rs
    rust/text_bridge/src/graphemes.rs
    rust/text_bridge/src/outlines.rs rust/text_bridge/src/frozen.rs rust/text_bridge/src/tests.rs
    rust/text_bridge/src/typography_layout.rs rust/text_bridge/src/typography_tests.rs
    tools/build_text_bridge.py
    include/vecto/text/text_bridge.h
    assets/fonts/NotoSans-Regular.ttf assets/fonts/NotoSansArabic-Regular.ttf
  VERBATIM
)
add_custom_target(vecto_text_rust_build DEPENDS "${VECTO_TEXT_RUST_LIBRARY}")
add_library(vecto_text_rust STATIC IMPORTED GLOBAL)
set_target_properties(vecto_text_rust PROPERTIES IMPORTED_LOCATION "${VECTO_TEXT_RUST_LIBRARY}")
if(WIN32)
  set_property(TARGET vecto_text_rust PROPERTY INTERFACE_LINK_LIBRARIES
    "ws2_32.lib;userenv.lib;ntdll.lib;bcrypt.lib;advapi32.lib")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(VECTO_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
  find_package(Threads REQUIRED)
  set_property(TARGET vecto_text_rust PROPERTY INTERFACE_LINK_LIBRARIES
    "PkgConfig::VECTO_FONTCONFIG;Threads::Threads;${CMAKE_DL_LIBS}")
endif()
add_dependencies(vecto_text_rust vecto_text_rust_build)

include(cmake/skia_pathops.cmake)
include(cmake/audio_model.cmake)
target_sources(vecto_model PRIVATE
  src/evaluation/graph_particles.cpp
  src/evaluation/image_evaluator.cpp
  src/document/perspective.cpp src/modifiers/perspective_path.cpp
  src/document/perspective_creation.cpp
  src/document/document_release.cpp
  src/document/document_collapse.cpp
  src/evaluation/collapse_capture.cpp
  src/document/attachment_document.cpp
  src/document/rope_document.cpp
  src/document/fluid_document.cpp
  src/evaluation/rope_evaluator.cpp
  src/evaluation/soft_body_evaluator.cpp
  src/evaluation/soft_body_compiler.cpp
  src/evaluation/physics_soft_cloner.cpp
  src/document/motion_bake_document.cpp
  src/document/base_paint.cpp
  src/document/artboard_background_document.cpp
  src/document/serialization.cpp
  src/document/serialization_encode.cpp
  src/document/selection_object.cpp
  src/document/semantic_selection.cpp
  src/document/semantic_selection_compare.cpp
  src/document/serialization_io.cpp
  src/document/document_view_settings.cpp
  src/evaluation/rectangle_evaluator.cpp
  src/evaluation/canvas_view_rotation.cpp
  src/evaluation/physics_force_evaluator.cpp
  src/evaluation/physics_constraint_evaluator.cpp
  src/evaluation/physics_cloner_evaluator.cpp
  src/evaluation/physics_evaluator.cpp
  src/evaluation/physics_fracture_scene.cpp
  src/evaluation/physics_constraint_motion.cpp
  src/evaluation/fluid_physics.cpp
  src/evaluation/fluid_shape_seed.cpp
  src/evaluation/fluid_output.cpp src/evaluation/fluid_data_field.cpp
  src/evaluation/collision_proxy_cache.cpp
  src/geometry/collision_proxy.cpp
  src/geometry/filled_region_triangulation.cpp
  src/geometry/constrained_delaunay.cpp
  src/geometry/soft_body_mesh.cpp
  src/geometry/soft_body_skin.cpp
  src/evaluation/physics_snapshot.cpp
  src/evaluation/animation_evaluator.cpp
  src/evaluation/constraint_frame.cpp
  src/evaluation/rig_pose.cpp
  src/evaluation/rig_pose_layer.cpp
  src/evaluation/object_constraint_pass.cpp
  src/evaluation/object_constraint_kinds.cpp
  src/evaluation/dimension_evaluation.cpp
  src/evaluation/attachment_point_mapping.cpp
  src/evaluation/constraint_secondary_motion.cpp
  src/evaluation/constraint_spring_chain.cpp
  src/evaluation/composition_evaluator.cpp
  src/document/artboard_dependencies.cpp
  src/evaluation/workspace_evaluator.cpp
  src/evaluation/composition_time.cpp
  src/evaluation/playback_evaluator.cpp
  src/evaluation/playback_handle_refresh.cpp
  src/evaluation/playback_frame_retention.cpp
  src/evaluation/playback_scene_storage.cpp
  src/evaluation/echo_evaluator.cpp
  src/evaluation/motion_blur_deformation.cpp
    src/evaluation/appearance_evaluator.cpp
    src/evaluation/crosshatch_motion.cpp src/evaluation/shadow_space.cpp
    src/evaluation/fx_pass_view.cpp
    src/evaluation/effect_settings_copy.cpp
    src/evaluation/fx_graph_compile.cpp
    src/evaluation/graph_image_program.cpp
    src/evaluation/graph_image_sources.cpp
    src/evaluation/graph_attribute_raster.cpp
    src/evaluation/fx_pass_fields.cpp
    src/evaluation/material_source_binding.cpp
    src/evaluation/material_channel_capture.cpp
    src/evaluation/mask_object_evaluation.cpp
    src/evaluation/corner_pin.cpp
    src/evaluation/lens_distortion_mapping.cpp
    src/evaluation/swirl_bounds.cpp
    src/evaluation/effect_field_raster.cpp src/evaluation/effect_field_map_cache.cpp
    src/evaluation/appearance_entry_evaluation.cpp
    src/evaluation/slice_effect_evaluation.cpp
    src/evaluation/coordinate_space_evaluation.cpp
    src/evaluation/coordinate_space_mapping.cpp
    src/evaluation/coordinate_space_mesh.cpp
    src/evaluation/slice_region_geometry.cpp
  src/evaluation/path_gradient_evaluator.cpp
  src/evaluation/effect_quality.cpp
  src/evaluation/boolean_evaluator.cpp
  src/evaluation/live_paint_evaluator.cpp
  src/evaluation/blend_evaluator.cpp
  src/evaluation/blend_range.cpp
  src/evaluation/blend_spline.cpp
  src/evaluation/blend_spline_spaced.cpp
  src/evaluation/morph_evaluator.cpp
  src/evaluation/morph_topology.cpp
  src/evaluation/drawing_tween_evaluation.cpp
  src/evaluation/trail_evaluator.cpp
  src/evaluation/replay_invalidation.cpp
  src/evaluation/sampled_appearance_invalidation.cpp
  src/evaluation/parallel_walk.cpp
  src/evaluation/trail_sources.cpp
  src/evaluation/trail_history.cpp
  src/evaluation/trail_drawing.cpp
  src/evaluation/knife_evaluator.cpp
  src/document/knife_document.cpp
  src/evaluation/cloner_placement_evaluator.cpp
  src/evaluation/effector_field_evaluator.cpp
  src/evaluation/clone_space_sources.cpp
  src/evaluation/optical_flow_accumulate.cpp
  src/evaluation/optical_flow_chain.cpp
  src/evaluation/optical_flow_frames.cpp
  src/evaluation/optical_flow_analysis.cpp
  src/evaluation/depth_ai_analysis.cpp
  src/evaluation/depth_ai_frames.cpp
  src/evaluation/depth_ai_focus.cpp
  src/evaluation/optical_flow_codec.cpp
  src/evaluation/optical_flow_disk_cache.cpp
  src/evaluation/optical_flow_estimation.cpp
  src/evaluation/optical_flow_field_sampler.cpp
  src/evaluation/optical_flow_grid_build.cpp
  src/evaluation/object_motion.cpp
  src/evaluation/object_motion_resolver.cpp
  src/evaluation/object_field_sampler.cpp
  src/evaluation/path_field_data.cpp
  src/evaluation/path_field_spline_3d.cpp
  src/evaluation/appearance_probe.cpp
  src/evaluation/packing_evaluator.cpp
  src/evaluation/circle_packing_evaluator.cpp
  src/evaluation/circle_packing_layout.cpp
  src/evaluation/circle_packing_apollonian.cpp
  src/evaluation/puzzle_evaluator.cpp
  src/evaluation/halftone_evaluator.cpp src/evaluation/halftone_glyph_marks.cpp
  src/evaluation/speed_lines_evaluator.cpp
  src/evaluation/image_trace_evaluator.cpp
  src/evaluation/image_trace_history.cpp
    src/geometry/image_trace.cpp
    src/geometry/image_trace_antialias.cpp
    src/geometry/image_trace_palette.cpp
    src/geometry/image_trace_regions.cpp
  src/geometry/image_trace_contours.cpp
    src/geometry/image_trace_fit.cpp
    src/geometry/image_trace_reconstruct.cpp
  src/evaluation/point_distribution.cpp
  src/evaluation/point_source_evaluator.cpp src/evaluation/dependency_index.cpp
  src/evaluation/packing_collision.cpp
  src/evaluation/generate_evaluator.cpp src/evaluation/generate_field_sampling.cpp src/evaluation/repeat_evaluator.cpp src/evaluation/generated_draw_order.cpp
  src/evaluation/transform_modifier_evaluator.cpp src/evaluation/modifier_input_evaluation.cpp src/evaluation/deformer_input.cpp src/evaluation/grid_split_evaluator.cpp src/evaluation/generate_path_dispatch.cpp src/evaluation/overlap_trim_evaluator.cpp
  src/evaluation/extend_stabilization_evaluator.cpp
  src/evaluation/hierarchy_evaluator.cpp src/evaluation/hierarchy_root_publication.cpp src/evaluation/canvas_isolation.cpp src/evaluation/filter_layer_scope.cpp src/evaluation/draw_item_runs.cpp src/evaluation/instance_override_overlay.cpp
  src/evaluation/character_draw_order_items.cpp  # GAME-035
  src/evaluation/pattern_evaluation.cpp
  src/document/pattern_paint_wrap.cpp
  src/evaluation/primitive_evaluator.cpp
  src/evaluation/primitive_field_sampling.cpp
  src/evaluation/graph_field_layers.cpp
  src/evaluation/path_evaluator.cpp
  src/geometry/primitive_geometry.cpp
  src/geometry/primitive_point_geometry.cpp
  src/geometry/rose_geometry.cpp
  src/geometry/maurer_rose_geometry.cpp
  src/geometry/lissajous_geometry.cpp
  src/geometry/hypocycloid_geometry.cpp
  src/geometry/fractal_curve_geometry.cpp
  src/document/pattern_grid_properties.cpp
  src/document/qr_code_properties.cpp
  src/document/qr_code_payload.cpp
  src/geometry/qr_code_geometry.cpp
  src/geometry/pattern_grid_geometry.cpp
  src/geometry/pattern_grid_periodic.cpp
  src/geometry/pattern_grid_radial_voronoi.cpp
  src/geometry/pattern_grid_hat.cpp
  src/geometry/cloud_geometry.cpp
  src/geometry/editable_path_geometry.cpp
  src/geometry/live_corner_geometry.cpp
  src/geometry/generate.cpp
  src/geometry/generate_vertex_bevel.cpp
  src/geometry/generate_bezier_handles.cpp
  src/geometry/marker_shapes.cpp
  src/geometry/vertex_bevel_network.cpp
    src/geometry/maze.cpp
    src/geometry/maze_route.cpp
    src/geometry/maze_cutters.cpp
    src/geometry/maze_border.cpp
  src/geometry/maze_mesh.cpp
  src/geometry/maze_square_grid.cpp
  src/geometry/grid_split.cpp src/geometry/speed_lines_layout.cpp src/geometry/rain_drops_simulation.cpp
  src/geometry/halftone_glyphs.cpp
  src/geometry/puzzle.cpp src/geometry/puzzle_arrangement.cpp src/geometry/puzzle_cleanup.cpp
  src/geometry/puzzle_flow.cpp
  src/geometry/puzzle_layouts.cpp src/geometry/puzzle_paths.cpp src/geometry/puzzle_tabs.cpp
  src/geometry/generate_cross_cut.cpp
  src/geometry/generate_edge_highlight.cpp
  src/geometry/knife.cpp
  src/geometry/boolean_punch.cpp
  src/geometry/generate_connect_nearest.cpp
  src/geometry/growth.cpp
  src/geometry/growth_output.cpp
  src/geometry/growth_network.cpp
  src/geometry/growth_branching.cpp
  src/geometry/growth_differential.cpp
  src/geometry/growth_physarum.cpp
  src/geometry/growth_eden.cpp
  src/geometry/generate_convex_hull.cpp
  src/geometry/generate_trim.cpp
  src/geometry/generate_trim_network.cpp
  src/geometry/generate_extend.cpp
  src/geometry/path_reverse.cpp
  src/geometry/sdf_blend.cpp
  src/geometry/sdf_blend_contours.cpp
  src/geometry/fluid_surface.cpp
  src/geometry/generate_topology.cpp
  src/geometry/curve_interpolation.cpp
  src/geometry/generate_interpolation.cpp
  src/geometry/field_spaced_resample.cpp src/geometry/curve_sites.cpp src/geometry/set_transfer.cpp
  src/geometry/generate_path_outline.cpp
  src/geometry/variable_polyline_stroke.cpp
  src/geometry/path_hit.cpp
  src/geometry/path_gradient.cpp
  src/geometry/variable_width_stroke.cpp
    src/geometry/brush.cpp
  src/geometry/brush_dynamics.cpp
  src/geometry/brush_texture.cpp
  src/geometry/brush_mapping.cpp
  src/geometry/pencil_fit.cpp
  src/geometry/contour_fit.cpp
  src/geometry/primitive_fit.cpp
  src/geometry/shape_builder.cpp
  src/geometry/live_paint_faces.cpp
  src/tools/snapping.cpp
  src/evaluation/text_evaluator.cpp
  src/evaluation/text_font_completion.cpp
  src/evaluation/artistic_text_evaluator.cpp
  src/evaluation/text_effector_evaluator.cpp
  src/evaluation/text_effector_prepare.cpp
  src/modifiers/bend.cpp
  src/modifiers/path_following_wave.cpp
  src/modifiers/wave_profile.cpp
  src/modifiers/inflate_path.cpp
  src/modifiers/angle_snap_path.cpp
  src/modifiers/fit_curve_envelope.cpp
  src/modifiers/fit_curve_surface.cpp
  src/modifiers/fit_curve_merit.cpp
  src/modifiers/fit_curve_optimization.cpp
  src/modifiers/fit_curve_map.cpp
  src/modifiers/fit_curve_path.cpp
  src/modifiers/slice_extend_cutters.cpp
  src/modifiers/slice_extend_path.cpp
  src/evaluation/slice_extend_batch.cpp
  src/evaluation/fit_curve_reference.cpp
  src/evaluation/curve_reference.cpp
  src/modifiers/material_mapping.cpp
  src/modifiers/advanced_deformers.cpp
  src/modifiers/envelope_path_projection.cpp
  src/modifiers/rig_binding_map.cpp
  src/modifiers/rig_delta_mush.cpp
  src/modifiers/rig_auto_weights.cpp
  src/modifiers/rig_weight_paint.cpp
  src/evaluation/coherent_path_fit.cpp
  src/modifiers/raster_warp_mesh.cpp
  src/modifiers/curl.cpp
  src/modifiers/curl_network.cpp
  src/modifiers/curl_network_topology.cpp
  ${VECTO_BOOLEAN_GEOMETRY_SOURCE}
)
add_library(vecto_application STATIC
  src/application/composition_proof.cpp
  src/application/evaluation_worker.cpp
  src/application/evaluation_session.cpp src/application/canvas_isolation_editor.cpp
  src/application/image_defects.cpp
  src/application/font_manager.cpp
  src/application/image_editor.cpp src/application/render_passes.cpp src/application/render_pass_editor.cpp
  src/application/editorial_editor.cpp
  src/application/composition_editor.cpp
  src/application/artboard_fit_editor.cpp
  src/application/exposure_sheet.cpp
  src/application/storyboard_editor.cpp
  src/application/storyboard_voice_editor.cpp
  src/application/artboard_grid_editor.cpp
  src/application/histogram.cpp
  src/application/lens_flare_spot_reports.cpp
  src/application/recording_cleanup_editor.cpp
  src/application/sound_audio_editor.cpp
  src/application/sound_beat_map_editor.cpp
  src/application/physics_force_editor.cpp
  src/application/physics_constraint_editor.cpp
  src/application/mask_editor.cpp
  src/application/mask_cryptomatte.cpp
  src/application/attachment_editor.cpp
  src/application/physics_editor.cpp
  src/application/solid_editor.cpp
  src/application/parametric_3d_creation.cpp
  src/application/plane_editor.cpp
  src/application/spatial_pose.cpp
  src/application/solid_lighting_editor.cpp
  src/application/solid_property_edits.cpp
  src/application/physics_bake.cpp
  src/application/physics_bake_editor.cpp
  src/application/animation_editor.cpp
  src/application/animation_clip_commands.cpp
  src/application/animation_event_commands.cpp
  src/application/animation_layer_commands.cpp
  src/application/timeline_marker_editor.cpp
  src/application/animation_curve_editor.cpp
  src/application/animation_key_tool_edit.cpp
  src/application/animation_key_simplify.cpp
  src/application/motion_path_key_editor.cpp
  src/application/animation_track_editor.cpp
  src/application/visibility_range_editor.cpp
  src/application/appearance_editor.cpp
  src/application/swatch_editor.cpp
  src/application/material_commands.cpp
  src/application/swatch_gradient_editor.cpp
  src/application/swatch_library_editor.cpp
  src/application/bend_editor.cpp
  src/application/boolean_editor.cpp
  src/application/color_picker.cpp
  src/application/common_properties.cpp
  src/application/custom_property_editor.cpp
  src/application/rig_pose_editor.cpp
  src/application/constraint_space_switch.cpp
  src/application/rig_mirror_editor.cpp
  src/application/rig_symmetry_editor.cpp
  src/application/character_definition_editor.cpp
  src/application/retarget_map_commands.cpp
  src/application/character_template_editor.cpp
  src/application/rig_symmetry_sync.cpp
  src/application/rig_joint_editor.cpp
  src/application/rig_pose_mirror.cpp
  src/application/rig_pose_library.cpp
  src/application/rig_presets.cpp
  src/application/rig_weight_transfer.cpp
  src/application/presented_property_value.cpp
  src/application/cloner_property_editor.cpp
  src/application/editor.cpp
  src/application/published_frame.cpp
  src/application/editor_property_targets.cpp
  src/application/editor_session.cpp
  src/application/output_preset_editor.cpp
  src/application/artboard_background_editor.cpp
  src/application/hierarchy_state_editor.cpp
  src/application/editor_alignment.cpp
  src/application/pivot_editor.cpp
  src/application/editor_document.cpp
  src/application/project_sessions.cpp src/application/document_backups.cpp
  src/application/effect_editor.cpp src/application/video_denoise_editing.cpp
  src/application/fx_graph_editor.cpp
  src/application/focus_blur_commands.cpp
  src/application/effect_property_match.cpp
  src/application/hsv_curve_editing.cpp
  src/application/auto_gain_curve_editing.cpp
  src/application/swirl_curve_editing.cpp
  src/application/light_wrap_curve_editing.cpp
  src/application/distance_falloff_editing.cpp
  src/application/morphology_profile_editing.cpp
  src/application/spectral_refraction_editing.cpp
  src/application/lens_flare_editing.cpp
  src/application/displayed_owner_inputs.cpp
  src/application/effect_compare_editor.cpp src/application/lens_flare_preset_editor.cpp
  src/application/particle_look_gradient_editor.cpp
  src/application/effector_field_editor.cpp src/application/modifier_input_editor.cpp
  src/application/paint_field_editor.cpp
  src/application/generic_creation_editor.cpp
  src/application/selection_object_creation.cpp
  src/application/particle_spawn_condition_creation.cpp
  src/application/dimension_editor.cpp
  src/application/layer_3d_authoring.cpp
  src/application/perspective_editor.cpp
  src/application/layout_editor.cpp
  src/application/generate_editor.cpp
  src/application/material_editor.cpp
  src/application/object_commands.cpp
  src/application/instance_view_edits.cpp
  src/application/object_compositing_editor.cpp
  src/application/path_gradient_editor.cpp
  src/application/generate_property_editor.cpp
  src/application/property_editor.cpp
  src/application/layer_3d_export_edits.cpp
  src/application/procedural_animation_edit.cpp
  src/application/path_editor.cpp src/application/path_unround.cpp src/application/path_delete_fit.cpp
  src/application/path_point_binding_editor.cpp
  src/application/shape_resize_editor.cpp
  src/application/selection_resize.cpp
  src/application/held_children.cpp
  src/application/point_cloud_editor.cpp
  src/application/path_conversion_editor.cpp
  src/application/spline_3d_editor.cpp
  src/application/path_merge_editor.cpp src/application/path_split_editor.cpp
  src/application/release_editor.cpp
  src/application/collapse_editor.cpp
  src/application/path_pattern_selection.cpp
  src/application/pen_editor.cpp
  src/application/point_selection_tag_editor.cpp
  src/application/pencil_editor.cpp
  src/application/path_cleanup_fit.cpp
  src/application/pencil_primitive_editor.cpp
  src/application/brush_editor.cpp
  src/application/brush_library.cpp
  src/application/brush_presets.cpp
  src/application/brush_preset_art.cpp
  src/application/brush_preset_marks.cpp src/application/brush_preset_stamps.cpp
  src/application/brush_preset_ink.cpp
  src/application/brush_artwork.cpp
  src/application/shape_builder_editor.cpp
  src/application/text_editor.cpp
  src/application/workspace.cpp
  src/application/fluid_editor.cpp
  src/application/color_exposure.cpp
  src/application/rope_editor.cpp
  src/application/animation_procedure_editor.cpp
  src/application/motion_audition_editor.cpp
  src/application/motion_bake.cpp
  src/application/motion_bake_editor.cpp
  src/application/point_generator_editor.cpp
  src/application/blob_brush_editor.cpp
  src/application/twirl_brush_editor.cpp
  src/application/knife_editor.cpp
)
add_library(vecto::application ALIAS vecto_application)
include("${CMAKE_CURRENT_LIST_DIR}/reference_sources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/product_extensions.cmake")
target_link_libraries(vecto_model PUBLIC vecto_text_rust)
target_link_libraries(vecto_application PUBLIC vecto_model)
if(VECTO_SKIA_READY)
  target_include_directories(vecto_model PRIVATE "${VECTO_SKIA_ROOT}")
  target_link_libraries(vecto_model PRIVATE
    vecto_skia_pathops vecto_skia_binary ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES})
  target_compile_definitions(vecto_model PRIVATE ${VECTO_SKIA_PLATFORM_DEFINITIONS})
endif()
if(MSVC)
  target_compile_options(vecto_application PRIVATE /W4 /permissive- /EHsc)
  set_property(TARGET vecto_application PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
else()
  target_compile_options(vecto_application PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(BUILD_TESTING)
  add_executable(vecto-slice008-benchmark benchmarks/slice008_benchmark.cpp)
  target_link_libraries(vecto-slice008-benchmark PRIVATE vecto::application)
  target_compile_features(vecto-slice008-benchmark PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(vecto-slice008-benchmark PRIVATE /EHsc)
    set_property(TARGET vecto-slice008-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()

  add_executable(vecto-command-search-benchmark benchmarks/command_search_benchmark.cpp)
  target_link_libraries(vecto-command-search-benchmark PRIVATE vecto::application)
  target_compile_features(vecto-command-search-benchmark PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(vecto-command-search-benchmark PRIVATE /EHsc)
    set_property(TARGET vecto-command-search-benchmark
      PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()

  add_executable(vecto-slice013-benchmark benchmarks/slice013_benchmark.cpp)
  target_link_libraries(vecto-slice013-benchmark PRIVATE vecto::application)
  target_compile_features(vecto-slice013-benchmark PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(vecto-slice013-benchmark PRIVATE /EHsc)
    set_property(TARGET vecto-slice013-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()

  add_executable(vecto-slice009-benchmark benchmarks/slice009_benchmark.cpp)
  target_link_libraries(vecto-slice009-benchmark PRIVATE vecto::application)
  target_compile_features(vecto-slice009-benchmark PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(vecto-slice009-benchmark PRIVATE /EHsc)
    set_property(TARGET vecto-slice009-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()
endif()

if((WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND VECTO_QT_READY AND VECTO_SKIA_READY)
  add_library(vecto_skia_renderer STATIC
    src/renderer/skia_image_draw.cpp src/renderer/skia_cryptomatte.cpp src/renderer/skia_render_caches.cpp
    src/renderer/skia_optical_flow.cpp
    src/renderer/skia_video_retime.cpp
    src/renderer/skia_video_image.cpp
    src/renderer/skia_color_processor.cpp
    src/renderer/skia_hdr_display_transform.cpp
    src/renderer/skia_display_transform.cpp src/renderer/composition_display_chrome.cpp
    src/renderer/canvas_view_presentation.cpp
    src/renderer/skia_proof_transform.cpp
    src/renderer/skia_scene_draw.cpp src/renderer/scene_damage_planner.cpp src/renderer/skia_artwork_tiles.cpp
    src/renderer/skia_scope_draw.cpp src/renderer/skia_layer_3d_draw.cpp
    src/renderer/skia_pattern_draw.cpp
    src/renderer/skia_catcher_outlines.cpp
    src/renderer/retained_scope_identities.cpp src/renderer/skia_halftone_batch.cpp
    src/renderer/skia_appearance_probe.cpp
  src/renderer/skia_point_selection_tag_overlay.cpp
    src/renderer/skia_blend_mode.cpp
    src/renderer/skia_blend_mesh.cpp
    src/renderer/skia_float_mesh.cpp src/renderer/skia_particle_batch.cpp
    src/renderer/skia_brush_draw.cpp
    src/renderer/skia_brush_mesh.cpp
    src/renderer/skia_brush_texture.cpp
    src/renderer/skia_snapping_overlay.cpp
    src/renderer/skia_graph_node_handles.cpp
    src/renderer/skia_overlay_label.cpp
    src/renderer/skia_shape_builder_overlay.cpp
    src/renderer/skia_material_draw.cpp
  src/renderer/skia_material_mesh.cpp
  src/renderer/skia_raster_warp_draw.cpp
    src/renderer/skia_path_gradient.cpp
    src/renderer/skia_pen_preview.cpp
  src/renderer/skia_playback_cache.cpp src/renderer/skia_resource_usage.cpp src/renderer/skia_pixel_preview.cpp
    src/renderer/skia_raster_cache.cpp
    src/renderer/skia_appearance_cache.cpp)
  include(cmake/renderer_effect_sources.cmake)
  target_include_directories(vecto_skia_renderer PRIVATE
    include src "${VECTO_SKIA_ROOT}")
  target_link_libraries(vecto_skia_renderer PRIVATE
    vecto::application vecto::color vecto_skia_binary ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES})
  target_compile_definitions(vecto_skia_renderer PRIVATE
    ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_features(vecto_skia_renderer PRIVATE cxx_std_20)
  include(cmake/renderer_icons.cmake)
  if(MSVC)
    target_compile_options(vecto_skia_renderer PRIVATE /EHsc)
    set_property(TARGET vecto_skia_renderer PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  endif()

  if(NOT TARGET vecto_color)
    message(FATAL_ERROR "Production desktop requires the pinned OCIO color adapter")
  endif()
  if(WIN32)
  include("${CMAKE_CURRENT_LIST_DIR}/vulkan_presenter.cmake")

  include("${CMAKE_CURRENT_LIST_DIR}/desktop_window_sources.cmake")
  add_executable(Vecto
    ${VECTO_DESKTOP_WINDOW_SOURCES}
    src/ui/windows/font_manager_window.cpp
    src/ui/windows/font_manager_dialogs.cpp
    src/ui/windows/font_manager_service.cpp
    src/ui/windows/font_manager_settings_win.cpp
    src/ui/windows/font_manager_platform_win.cpp
  )
  target_link_libraries(Vecto PRIVATE vecto_product_presenter vecto_skia_renderer)
  enable_language(RC)
  configure_file(packaging/windows/vecto.rc.in "${CMAKE_CURRENT_BINARY_DIR}/vecto.rc" @ONLY)
  target_sources(Vecto PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/vecto.rc")
  # The resource compiler does not scan ICON paths; recompile when the icon changes.
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/vecto.rc" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/app/brand/vecto.ico")
  qt_add_resources(Vecto vecto_brand
    PREFIX "/vecto"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/app"
    FILES assets/app/brand/vecto-icon.png
  )
  target_include_directories(Vecto PRIVATE include src "${VECTO_SKIA_ROOT}")
  if(TARGET vecto_image_io)
    target_link_libraries(Vecto PRIVATE vecto::image_io)
    target_compile_definitions(Vecto PRIVATE VECTO_LINKED_IMAGES)
    vecto_deploy_image_io(Vecto)
  endif()
  vecto_deploy_color(Vecto)
  target_link_libraries(Vecto PRIVATE vecto::color
    vecto::application vecto::qt_boundary vecto_skia_binary
    Qt6::Core Qt6::Gui Qt6::Widgets ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES}
    Vulkan::Vulkan Winhttp.lib Crypt32.lib Shell32.lib
  )
  target_compile_definitions(Vecto PRIVATE
    ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN
    VECTO_PRODUCT_SCENE
  )
  target_compile_features(Vecto PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(Vecto PRIVATE /EHsc)
    set_source_files_properties(${VECTO_DESKTOP_WINDOW_SOURCES}
      PROPERTIES COMPILE_OPTIONS "/bigobj")
    target_link_options(Vecto PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
  endif()
  set_target_properties(Vecto PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)

  # A developer build must be directly launchable from Explorer. Keep the minimal
  # locked Qt runtime beside Vecto.exe rather than relying on a façade-injected PATH or
  # the workstation's Qt plugin search path. POST_BUILD covers targeted Vecto rebuilds;
  # the ALL target also repairs a manually removed runtime on an otherwise up-to-date build.
  set(_vecto_runtime_deploy_script "${CMAKE_SOURCE_DIR}/cmake/deploy_vecto_runtime.cmake")
  set(_vecto_runtime_deploy_command
    "${CMAKE_COMMAND}"
    "-DVECTO_RUNTIME_OUTPUT_DIR=$<TARGET_FILE_DIR:Vecto>"
    "-DVECTO_RUNTIME_QT_ROOT=${VECTO_QT_ROOT}"
    -P "${_vecto_runtime_deploy_script}"
  )
  add_custom_command(TARGET Vecto POST_BUILD
    COMMAND ${_vecto_runtime_deploy_command}
    COMMENT "Deploying the minimal Qt runtime beside Vecto.exe"
    VERBATIM
  )
  add_custom_target(vecto-deploy-runtime ALL
    COMMAND ${_vecto_runtime_deploy_command}
    DEPENDS Vecto "${_vecto_runtime_deploy_script}"
    COMMENT "Checking the directly launchable Vecto runtime"
    VERBATIM
  )

  if(BUILD_TESTING)
    add_executable(vecto-slice004-benchmark
      benchmarks/slice004_benchmark.cpp)
    target_link_libraries(vecto-slice004-benchmark PRIVATE vecto_skia_renderer)
    target_include_directories(vecto-slice004-benchmark PRIVATE
      include src "${VECTO_SKIA_ROOT}")
    target_link_libraries(vecto-slice004-benchmark PRIVATE
      vecto::application vecto_skia_binary
      ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES} psapi.lib)
    target_compile_definitions(vecto-slice004-benchmark PRIVATE
      ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(vecto-slice004-benchmark PRIVATE cxx_std_20)
    if(MSVC)
      set_property(TARGET vecto-slice004-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
      target_compile_options(vecto-slice004-benchmark PRIVATE /EHsc)
    endif()

    add_executable(vecto-slice005-benchmark
      benchmarks/slice005_benchmark.cpp)
    target_link_libraries(vecto-slice005-benchmark PRIVATE vecto_skia_renderer)
    target_include_directories(vecto-slice005-benchmark PRIVATE
      include src "${VECTO_SKIA_ROOT}")
    target_link_libraries(vecto-slice005-benchmark PRIVATE
      vecto::application vecto_skia_binary
      ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES} psapi.lib bcrypt.lib)
    target_compile_definitions(vecto-slice005-benchmark PRIVATE
      ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(vecto-slice005-benchmark PRIVATE cxx_std_20)
    if(MSVC)
      set_property(TARGET vecto-slice005-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
      target_compile_options(vecto-slice005-benchmark PRIVATE /EHsc)
    endif()

    add_executable(vecto-primitive001-benchmark
      benchmarks/primitive001_benchmark.cpp benchmarks/primitive001_fixture.cpp)
    target_link_libraries(vecto-primitive001-benchmark PRIVATE vecto_skia_renderer)
    target_include_directories(vecto-primitive001-benchmark PRIVATE
      include src "${VECTO_SKIA_ROOT}")
    target_link_libraries(vecto-primitive001-benchmark PRIVATE
      vecto::application vecto_skia_binary
      ${VECTO_AUDITED_SKIA_SYSTEM_LIBRARIES} psapi.lib)
    target_compile_definitions(vecto-primitive001-benchmark PRIVATE
      ${VECTO_SKIA_PLATFORM_DEFINITIONS} NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_features(vecto-primitive001-benchmark PRIVATE cxx_std_20)
    if(MSVC)
      set_property(TARGET vecto-primitive001-benchmark PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
      target_compile_options(vecto-primitive001-benchmark PRIVATE /EHsc)
    endif()
    vecto_deploy_image_io(vecto-primitive001-benchmark)
  endif()
  else()
    include("${CMAKE_CURRENT_LIST_DIR}/linux_desktop.cmake")
  endif()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/barcode_deploy.cmake")
install(FILES "${CMAKE_SOURCE_DIR}/licenses/hatviz-BSD-3-Clause.txt" DESTINATION licenses)
if(TARGET Vecto AND NOT WIN32)
  add_custom_command(TARGET Vecto POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:Vecto>/licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${CMAKE_SOURCE_DIR}/licenses/hatviz-BSD-3-Clause.txt" "$<TARGET_FILE_DIR:Vecto>/licenses/"
    VERBATIM)
endif()

if(TARGET Qt6::Widgets)
  # Application file dialogs shared by document actions and every file picker,
  # plus the shared message, prompt and progress dialogs.
  add_library(vecto_file_browser STATIC src/ui/windows/file_browser_dialog.cpp
    src/ui/windows/file_address_bar.cpp src/ui/windows/file_places_list.cpp
    src/ui/windows/file_browser_support.cpp src/ui/windows/file_confirmation_dialog.cpp
    src/ui/windows/file_search_results.cpp src/ui/windows/product_dialog.cpp)
  target_include_directories(vecto_file_browser PUBLIC src)
  target_compile_features(vecto_file_browser PRIVATE cxx_std_20)
  target_link_libraries(vecto_file_browser PUBLIC Qt6::Widgets)
  set_property(TARGET vecto_file_browser PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  if(MSVC)
    target_compile_options(vecto_file_browser PRIVATE /EHsc)
  endif()
  if(TARGET Vecto)
    target_link_libraries(Vecto PRIVATE vecto_file_browser)
  endif()

  include(cmake/video_runtime.cmake)
  add_library(vecto_interface_settings STATIC
    src/ui/windows/interface_preferences.cpp
    src/ui/windows/playback_cache_preferences.cpp
    src/ui/windows/memory_cache_page.cpp
    src/ui/windows/video_settings_page.cpp src/ui/windows/backup_settings_page.cpp
    src/ui/windows/automation_settings_page.cpp src/ui/windows/settings_window.cpp
    src/ui/windows/rigging_settings_page.cpp src/ui/windows/file_type_registration.cpp)
  qt6_wrap_cpp(vecto_automation_preferences_moc src/ui/windows/automation_settings_page.hpp TARGET vecto_interface_settings)
  target_sources(vecto_interface_settings PRIVATE ${vecto_automation_preferences_moc})
  include(cmake/hotkeys.cmake)
  include(cmake/theme_editor.cmake)
  target_include_directories(vecto_interface_settings PUBLIC src)
  target_compile_features(vecto_interface_settings PRIVATE cxx_std_20)
  # Private DPI APIs stay inside the adapter for the pinned Qt 6.8.4 SDK.
  target_link_libraries(vecto_interface_settings PUBLIC Qt6::Widgets vecto::application vecto_file_browser vecto_video_runtime PRIVATE Qt6::GuiPrivate)
  set_property(TARGET vecto_interface_settings PROPERTY MSVC_RUNTIME_LIBRARY MultiThreaded)
  if(MSVC)
    target_compile_options(vecto_interface_settings PRIVATE /EHsc)
  endif()
  if(TARGET Vecto)
    target_link_libraries(Vecto PRIVATE vecto_interface_settings)
  endif()
endif()
include("${CMAKE_CURRENT_LIST_DIR}/curvature_sources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/thickness_sources.cmake")
target_include_directories(vecto_model SYSTEM PRIVATE "${VECTO_EARCUT_INCLUDE}")
target_compile_definitions(vecto_model PRIVATE VECTO_HAS_EARCUT)
if(VECTO_ENABLE_PHYSICS)
  target_compile_definitions(vecto_model PUBLIC VECTO_HAS_PHYSICS)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/model_effect_sources.cmake")
