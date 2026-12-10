target_sources(vecto_model PRIVATE src/document/motion_tracking.cpp src/document/tracking_surface.cpp src/document/tracking_lens.cpp src/document/lens_model.cpp src/document/lens_calibration.cpp src/document/camera_lens.cpp src/document/tracking_masks.cpp src/evaluation/tracking_mask_sampler.cpp src/evaluation/tracking_mask_digest.cpp src/document/motion_tracking_chunks.cpp src/document/motion_tracking_codec.cpp src/document/motion_tracking_records.cpp src/document/motion_tracking_validation.cpp src/document/motion_tracking_repair.cpp src/document/camera_solve.cpp src/document/camera_solve_codec.cpp src/document/camera_cleanup.cpp src/document/solve_point_cloud.cpp src/document/camera_solve_errors.cpp src/document/solved_camera.cpp src/evaluation/node_graph_solved_camera.cpp src/document/camera_scene.cpp src/evaluation/solved_camera_frame.cpp src/evaluation/landmark_constraint.cpp src/evaluation/node_graph_landmark.cpp src/document/tracking_enabled.cpp src/document/tracking_authored_properties.cpp src/document/document_hierarchy_validation.cpp
  src/document/object_constraint_track_codec.cpp src/evaluation/track_constraint.cpp src/evaluation/track_constraint_candidates.cpp
  src/evaluation/node_graph_tracking.cpp src/evaluation/node_graph_coupled_writes.cpp src/document/surface_pin.cpp src/document/copied_graph_references.cpp src/document/track_link.cpp src/evaluation/temporal_track_sample.cpp
  src/evaluation/tracking_stabilization.cpp
  # TRACK-002 T2b-2: Envelope Coordinate Mode (motion-tracking.md 8.2).
  src/document/envelope_coordinates.cpp src/document/path_point_graph.cpp src/evaluation/tracking_perspective_stabilization.cpp
  src/evaluation/node_graph_surface_stabilize.cpp src/document/surface_stabilize.cpp src/evaluation/tracking_plate_warp.cpp)
target_sources(vecto_application PRIVATE src/application/envelope_coordinate_commands.cpp src/application/tracking_surface_capture.cpp
  src/application/tracking_pin_envelope.cpp src/application/tracking_follow_surface.cpp src/application/tracking_perspective_commands.cpp
  src/application/motion_analysis.cpp src/application/lens_calibration_job.cpp src/application/camera_track_job.cpp src/application/camera_track_lens_prior.cpp src/application/camera_track_features.cpp src/application/camera_track_matching.cpp src/application/camera_track_commands.cpp src/application/camera_track_cleanup.cpp src/application/camera_track_enabled_keys.cpp src/application/camera_track_repair.cpp src/application/camera_scene_commands.cpp src/application/camera_scene_placement.cpp src/application/camera_scene_content.cpp
  src/application/dense_cloud_builder.cpp src/application/dense_cloud_match.cpp src/application/dense_cloud_frames.cpp src/application/multi_view_depth.cpp src/application/dense_cloud_learned.cpp src/application/dense_matcher.cpp src/application/feature_matcher.cpp src/application/dense_cloud_roma.cpp
  src/application/dense_cloud_job.cpp src/application/dense_cloud_commands.cpp
  src/application/tracking_commands.cpp src/application/tracking_job.cpp src/application/tracking_job_finish.cpp src/application/tracking_lanes.cpp src/application/tracking_surface_lanes.cpp src/application/tracking_surface_commands.cpp src/application/tracking_pin_surface.cpp src/application/tracking_repair.cpp src/application/tracking_lane.cpp src/application/tracking_status.cpp src/application/tracking_track_edits.cpp
  src/application/tracking_prefetch.cpp src/application/tracking_facts.cpp src/application/tracking_links.cpp src/application/tracking_analysis_commands.cpp src/application/tracking_job_masks.cpp
  src/application/track_link_commands.cpp src/application/tracking_stabilize_commands.cpp)
include("${CMAKE_CURRENT_LIST_DIR}/opencv.cmake")
if(TARGET vecto_desktop_widgets)
  target_sources(vecto_desktop_widgets PRIVATE src/ui/windows/motion_tracker_controls.cpp src/ui/windows/camera_solve_section.cpp src/ui/windows/camera_scene_section.cpp src/ui/windows/solved_camera_field.cpp src/ui/windows/tracking_scene_canvas.cpp src/ui/windows/tracking_marker_menu.cpp src/ui/windows/scene_placement_menu.cpp src/ui/windows/camera_cleanup_dialog.cpp src/ui/windows/camera_solve_error_plot.cpp src/ui/windows/camera_solve_errors_dialog.cpp src/ui/windows/tracking_solve_residuals.cpp src/ui/windows/tracking_point_cloud.cpp src/ui/windows/tracking_canvas.cpp src/ui/windows/tracking_canvas_handles.cpp src/ui/windows/tracking_surface_canvas.cpp src/ui/windows/tracking_surface_row.cpp src/ui/windows/tracking_analysis_section.cpp src/ui/windows/lens_calibration_dialog.cpp src/ui/windows/lens_calibration_session.cpp src/ui/windows/lens_calibration_map.cpp src/ui/windows/lens_presets.cpp src/ui/windows/tracking_attach_row.cpp src/ui/windows/tracking_track_row.cpp src/ui/windows/tracking_controller.cpp src/ui/windows/tracking_list_model.cpp src/ui/windows/tracking_list_view.cpp
    src/ui/windows/tracking_sampling.cpp src/ui/windows/tracking_pin_surface.cpp src/ui/windows/coordinate_mode_row.cpp src/ui/windows/perspective_stabilize_controls.cpp src/ui/windows/product_canvas_corner_pin_drag.cpp src/ui/windows/product_canvas_envelope_pin_drag.cpp src/ui/windows/track_constraint_controls.cpp
    src/ui/windows/tracking_field_link.cpp src/ui/windows/track_link_controls.cpp src/ui/windows/stabilize_controls.cpp)
endif()
if(TARGET Vecto)
  # TRACK-004 T4b: Lens Calibration opens a calibration clip file through the desktop's video media.
  target_sources(Vecto PRIVATE src/ui/windows/calibration_clip_opener.cpp)
endif()
if(TARGET vecto_skia_renderer)
  target_sources(vecto_skia_renderer PRIVATE src/renderer/skia_clone_stamp_overlay.cpp src/renderer/skia_effect_bounds.cpp src/renderer/skia_tracking_overlay.cpp src/renderer/skia_tracking_surface_overlay.cpp src/renderer/skia_solve_cloud_overlay.cpp src/renderer/skia_solve_residual_overlay.cpp src/renderer/skia_canvas_overlay.cpp src/renderer/skia_audio_waveform_overlay.cpp)
endif()
if(TARGET vecto-video-import-tests)
  target_include_directories(vecto-video-import-tests SYSTEM PRIVATE "${VECTO_FFMPEG_ROOT}/include")
  target_link_libraries(vecto-video-import-tests PRIVATE vecto_ffmpeg)
endif()
