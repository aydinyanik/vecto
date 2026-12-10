#include "product_canvas.hpp"
#include "material_texture_overlay.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/physics_commands.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "../../geometry/point_math.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "canvas_pixel_preview.hpp"
#include "canvas_separation_preview.hpp"

namespace vecto::ui::windows {
// The Tween bar's match lines, one themed chrome hue per shape pair.
void ProductCanvas::append_tween_match_lines(renderer::CanvasOverlay& overlay) const {
  if (!editor_.drawing_layers.tween_bar_layer() || !editor_.drawing_layers.tween_match_lines()) return;
  static constexpr std::array<QRgb, 6> kPairHues{0x5fb7ef, 0xef8f5f, 0x7fd88a, 0xd77fe0, 0xe8cf5a, 0x5fe0cf};
  for (const auto& line : editor_.frame.scene().tween_match_lines) {
    const auto hue = theme_color(QColor(kPairHues[line.pair % kPairHues.size()]));
    overlay.tween_match_lines.push_back({line.a, line.b, core::Color{hue.redF(), hue.greenF(), hue.blueF(), 0.7}});
  }
}

renderer::CanvasOverlay ProductCanvas::base_canvas_overlay() const {
  renderer::CanvasOverlay overlay;
#include "artboard_print_guides.inc"
  // Comparisons and submissions must use the same interaction state.
  overlay.interaction_active = dragging_ || primitive_press_view_ || text_frame_active_ || marquee_active_ ||
      active_handle_.has_value() || (motion_key_drag_ && motion_key_drag_->active) ||
      path_drag_.has_value() || path_segment_drag_.has_value() ||
      corner_radius_drag_.has_value() || path_gradient_drag_.has_value() ||
      gradient_tool_draw_.has_value() || material_gradient_drag_.has_value() || freeform_gesture_.has_value() ||
      pen_gesture_active_ || pencil_gesture_active_ ||
      stroke_width_drag_.has_value() ||
      artistic_text_handle_drag_.has_value() ||
      shape_builder_gesture_active_ || (pixel_edit_ && pixel_edit_->dragging) ||
      (gradient_sampling_ && gradient_sampling_->drawing);
  append_motion_paths(overlay);
  append_recording_path(overlay);
  append_field_heat_map(overlay); overlay.video_flow_debug = video_flow_debug_;
  overlay.pixel_preview = pixel_art_preview_ ? pixel_art_preview_->overlay_image() : nullptr;
  // The Separations Preview's plates take the artboard's place while it is on.
  if (separation_preview_ && separation_preview_->enabled()) overlay.pixel_preview = separation_preview_->overlay_image();
  append_layout_overlay(overlay);
  append_pattern_overlay(overlay);
  append_tracking_overlay(overlay);
  append_audio_waveforms(overlay);
  append_perspective_overlay(overlay);
  append_spatial_viewport_overlay(overlay);
  append_projected_text_overlay(overlay);
  append_knife_overlay(overlay);
  append_tween_match_lines(overlay);
  append_artboard_grid_overlay(overlay);
  for(const auto& line:material_texture_bounds(editor_))overlay.perspective_guides.push_back(line);
  if (show_image_trace_points_)
    append_image_trace_preview(editor_.session.displayed_document(), editor_.frame.scene(),
        editor_.session.selection().ordered, overlay);
  for (const auto& marker : empty_parent_markers())
    overlay.parent_markers.push_back({marker.world, marker.selected});
#include "product_canvas_physics_overlay.inc"
  for (auto& [id, shape] : null_shape_items()) overlay.null_shapes.push_back(std::move(shape));
  append_rig_overlay(overlay);
  if (probe_label_)
    overlay.labels.push_back({probe_label_->first, {14, 14},
                              probe_label_image_.image(probe_label_->second, devicePixelRatioF())});
  overlay.snap_preferences = snap_preferences_;
  overlay.transparency_background = transparency_background();
  overlay.light_workspace_background = light_workspace_background_;
  overlay.background_palette = canvas_theme_palette();
  overlay.hide_artboard_bounds = hide_artboard_bounds_;
  overlay.show_tile_repeats = tile_repeats_visible_;
  const bool snapping_can_be_used = dragging_ || active_handle_.has_value() ||
      path_drag_.has_value() || pen_tool_active_ || corner_radius_drag_.has_value() ||
      stroke_width_drag_.has_value() || artistic_text_handle_drag_.has_value() ||
      material_gradient_drag_.has_value() || path_gradient_drag_.has_value() ||
      hinge_drag_.has_value() || rig_drag_.has_value() || primitive_press_view_.has_value();
  overlay.snapping_interaction_active = snapping_can_be_used;
  const auto modifiers = QGuiApplication::keyboardModifiers() | handle_modifiers_;
  // Ctrl selects and edits points in the Pen/Node tools; it only snaps angles while a Pen path is drawn.
  const bool control_snaps = !path_drag_ && !path_marquee_press_ &&
      (!pen_tool_active_ || editor_.paths.pen_session() || pen_gesture_active_);
  if (snapping_can_be_used && !primitive_press_view_ &&
      ((control_snaps && modifiers.testFlag(Qt::ControlModifier)) ||
       modifiers.testFlag(Qt::ShiftModifier))) {
    overlay.snap_preferences.enabled = true;
  }
  const bool radial_grid_active = snapping_can_be_used &&
      overlay.snap_preferences.enabled;
  if (pointer_view_ && (radial_grid_active || active_snap_)) {
    overlay.pointer_world = current_projection().view_to_world(
        {pointer_view_->x(), pointer_view_->y()});
  }
  if (active_snap_) {
    overlay.snapping_label_world = active_snap_->snapped_world;
    overlay.snapping_feedback = active_snap_->overlays;
    const std::string label(core::snap_class_label(active_snap_->target_class));
    for (auto& primitive : overlay.snapping_feedback)
      if (primitive.label.empty()) primitive.label = label;
  }
#include "product_canvas_point_markers.inc"
  if (editor_.session.selection().primary && editor_.session.selection().ordered.size() == 1) {
    const auto id = *editor_.session.selection().primary;
    const auto* cloud = editor_.session.document().point_source(id);
    const auto world = cloud ? editor_.session.document().world_matrix(id) : std::nullopt;
    if (cloud && world && cloud->enabled && canvas_visible(editor_.session.document(), id)) {
      if (point_cloud_tool_active_ && editor_.session.document().find_point_cloud(id) && pointer_view_) {
        const auto inverse_world = core::inverse(*world);
        if (inverse_world) {
          const auto pointer_world = current_projection().view_to_world(
              {pointer_view_->x(), pointer_view_->y()});
          const auto local = core::transform_point(*inverse_world, pointer_world);
          overlay.show_point_cloud_brush = true;
          overlay.point_cloud_brush_center = pointer_world;
          overlay.point_cloud_brush_mode = point_cloud_gesture_ &&
                  !point_cloud_gesture_->radius_adjustment
              ? point_cloud_gesture_->settings.mode
              : core::point_cloud_brush_mode_for_modifiers(
                    point_cloud_brush_.mode,
                    QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier),
                    QGuiApplication::keyboardModifiers().testFlag(Qt::ControlModifier));
          const double radius = point_cloud_brush_.radius;
          const auto projection = current_projection();
          const auto edge_x = projection.world_to_view(core::transform_point(
              *world, {local.x + radius, local.y}));
          const auto edge_y = projection.world_to_view(core::transform_point(
              *world, {local.x, local.y + radius}));
          const double screen_radius = std::max(
              std::hypot(edge_x.x - pointer_view_->x(), edge_x.y - pointer_view_->y()),
              std::hypot(edge_y.x - pointer_view_->x(), edge_y.y - pointer_view_->y()));
          const auto segments = static_cast<std::size_t>(std::clamp(
              std::ceil(screen_radius * std::numbers::pi / 3.0), 48.0, 256.0));
          overlay.point_cloud_brush_outline.reserve(segments + 1);
          for (std::size_t index = 0; index <= segments; ++index) {
            const double angle = static_cast<double>(index) /
                static_cast<double>(segments) * std::numbers::pi * 2.0;
            overlay.point_cloud_brush_outline.push_back(core::transform_point(
                *world, {local.x + std::cos(angle) * radius,
                         local.y + std::sin(angle) * radius}));
          }
        }
      }
    }
  }
  append_paint_field_brush_overlay(overlay);
  append_blob_brush_overlay(overlay);
  append_twirl_overlay(overlay);
  append_rig_mesh_overlay(overlay);
  append_pixel_selection_overlay(overlay);
  append_fill_overlay(overlay);
  if (artistic_text_tool_active_ || editor_.session.text_edit()) {
    const auto handles = artistic_text_handle_layout();
    if (handles.valid) {
      overlay.show_artistic_text_handles = true;
      if (handles.guide)
        overlay.artistic_text_guide = *handles.guide;
      overlay.artistic_text_start = handles.start;
      overlay.artistic_text_end = handles.end;
      overlay.artistic_text_start_curve = handles.start_curve;
      overlay.artistic_text_end_curve = handles.end_curve;
      overlay.artistic_text_start_tangent = handles.start_tangent;
      overlay.artistic_text_end_tangent = handles.end_tangent;
      overlay.artistic_text_start_hovered = artistic_text_object_hovered_ ||
          (artistic_text_hovered_handle_ && *artistic_text_hovered_handle_);
      overlay.artistic_text_end_hovered = artistic_text_object_hovered_ ||
          (artistic_text_hovered_handle_ && !*artistic_text_hovered_handle_);
    }
  }
  if (command_search_preview_) {
    overlay.show_command_search_preview = true;
    overlay.command_search_preview_has_bounds = command_search_preview_->has_bounds;
    overlay.command_search_preview_quad = command_search_preview_->world_quad;
    overlay.command_search_preview_pivot = command_search_preview_->world_pivot;
    overlay.command_search_preview_dash_phase = command_search_preview_phase_;
  }
  if (const auto selected = editor_.session.selection().primary) {
    const auto& shown = editor_.session.displayed_document();
    const auto* sampler = shown.find_effector(*selected);
    if (!sampler) if (const auto parent = shown.parent_of(*selected)) sampler = shown.find_effector(*parent);
    if (sampler && sampler->kind == core::EffectorKind::sampler) {
      for (const auto& child : sampler->children) {
        const auto* path = shown.find_path(child);
        const auto world = shown.world_matrix(child);
        if (path && world) {
          overlay.sampler_probe = core::transform_canonical_path(
              std::make_shared<const core::CanonicalPath>(core::make_editable_path(*path)), *world);
          break;
        }
      }
    }
  }
  return overlay;
}
} // namespace vecto::ui::windows
