#pragma once

#include "reaction_diffusion_live.hpp"
#include "skia_scene_draw.hpp"
#include "vecto/application/histogram.hpp"

namespace vecto::renderer {

// Motion trajectories and spatial navigation chrome are drawn after the working
// scene has been composited.
// An unchanged scene also remains reusable when no trajectories are visible;
// scrubbing still updates motion_path_frame in that case.
// Require all other overlay state to match: cleanup previews/backgrounds can
// affect working pixels, and new overlay fields should invalidate by default.
inline bool motion_path_only_overlay_change(
    const std::optional<CanvasOverlay>& previous,
    const std::optional<CanvasOverlay>& current) {
  if (!previous || !current) return previous.has_value() == current.has_value();
  auto without_path_change = *current;
  without_path_change.motion_paths = previous->motion_paths;
  without_path_change.motion_path_frame = previous->motion_path_frame;
  without_path_change.active_motion_path = previous->active_motion_path;
  without_path_change.motion_path_pivots = previous->motion_path_pivots;
  without_path_change.view_orientation = previous->view_orientation;
  without_path_change.view_orientation_hover = previous->view_orientation_hover;
  without_path_change.spatial_view_control = previous->spatial_view_control;
  without_path_change.spatial_move = previous->spatial_move;
  without_path_change.spatial_move_handle = previous->spatial_move_handle;
  return without_path_change == *previous;
}

inline bool presentation_only_scene_reusable(
    const core::EvaluatedScene& scene, const std::shared_ptr<const std::uint8_t>& rendered_identity,
    const std::optional<CanvasOverlay>& previous,
    const std::optional<CanvasOverlay>& current) {
  // New analysis subscribers need the input stage even when scene pixels are unchanged.
  // Live Reaction Diffusion controls (Play, Restart, Freeze) change pixels without a new scene.
  return scene.paint_identity == rendered_identity &&
      !application::HistogramService::instance().needs_render(scene.playback.session_id) &&
      motion_path_only_overlay_change(previous, current) && !take_reaction_diffusion_redraw_request();
}

}  // namespace vecto::renderer
