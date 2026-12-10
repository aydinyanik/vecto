#include "product_canvas.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <numbers>

namespace vecto::ui::windows {
void ProductCanvas::append_pixel_selection_overlay(renderer::CanvasOverlay& overlay) const {
  // The selection is document-wide: on the targeted Paint Layer it shows on that
  // layer's grid; with no Paint Layer targeted it still shows where it was made.
  const auto& selection=editor_.paint_layers.pixel_selection_state();
  const auto current = pixel_edit_ ? std::optional(pixel_edit_->source.id) : editor_.paint_layers.pixel_selection_target();
  const auto target = current.value_or(selection.active ? selection.layer : core::Uuid{});
  const auto current_world = current ? editor_.paint_layers.paint_pixels_to_world(*current) : std::nullopt;
  if (current && !current_world) return;
  if (!current && (!selection.active || selection.mask.empty())) return;
  auto mapping = current_world ? *current_world : selection.to_world;
  const auto* mask = current ? editor_.paint_layers.pixel_selection_for(*current) : &selection.mask;
  if (pixel_preview_) mask = &*pixel_preview_;
  if (pixel_edit_ && pixel_edit_->transform) {
    mask = &pixel_edit_->original;
    mapping = core::compose(pixel_edit_->to_world, pixel_edit_->matrix);
    overlay.pixel_transform_handles = pixel_transform_handles();
  }
  if (mask) {
    overlay.pixel_selection_outline = *mask;
    overlay.pixel_selection_to_world = mapping;
  }
  // Quick Mask always shows Overlay, even with nothing selected; other displays
  // show coverage only while something is selected.
  if (quick_mask_ && target == editor_.paint_layers.pixel_selection_target()) {
    overlay.pixel_selection_display = core::PixelSelectionDisplay::overlay;
    overlay.pixel_selection_to_world = mapping;
    if ((paint_field_gesture_ && paint_field_gesture_->quick_mask) || (fill_gesture_ && fill_session_ && fill_session_->quick_mask))
      overlay.pixel_selection_tiles = quick_mask_tiles_;
    else if (mask) overlay.pixel_selection_mask = *mask;
  } else if (mask && (refine_ || pixel_options_.display != core::PixelSelectionDisplay::marching_ants)) {
    // Refine Edge shows soft edges: marching ants become Overlay while it runs.
    const bool ants = pixel_options_.display == core::PixelSelectionDisplay::marching_ants;
    overlay.pixel_selection_display = refine_ && ants ? core::PixelSelectionDisplay::overlay : pixel_options_.display;
    overlay.pixel_selection_mask = *mask;
  }
  if (!pixel_edit_ && mask && pixel_move_active()) overlay.pixel_transform_handles=pixel_transform_handles();
  overlay.pixel_selection_dash_phase = pixel_dash_phase_;
  if (!pixel_selection_tool_active_) return;
  append_smart_selection_overlay(overlay, mapping);
  std::vector<core::Point> points;
  if (pixel_edit_ && !pixel_edit_->transform && !pixel_edit_->released) {
    const auto& p = pixel_edit_->points;
    if (p.size() >= 2 && (pixel_options_.shape == core::PixelSelectionShape::rectangle || pixel_options_.shape == core::PixelSelectionShape::ellipse)) {
      if (pixel_options_.shape == core::PixelSelectionShape::rectangle)
        points = {p[0], {p[1].x,p[0].y}, p[1], {p[0].x,p[1].y}, p[0]};
      else for (int i = 0; i <= 96; ++i) {
        const auto angle = i*2*std::numbers::pi/96;
        points.push_back({(p[0].x+p[1].x)/2 + std::cos(angle)*(p[1].x-p[0].x)/2, (p[0].y+p[1].y)/2 + std::sin(angle)*(p[1].y-p[0].y)/2});
      }
    } else if (pixel_options_.shape == core::PixelSelectionShape::lasso || pixel_options_.shape == core::PixelSelectionShape::polygon) {
      points = p;
      if (pointer_view_) points.push_back(core::transform_point(pixel_edit_->from_world, current_projection().view_to_world({pointer_view_->x(),pointer_view_->y()})));
      if (!p.empty()) points.push_back(p.front());
    }
  }
  for (const auto p : points) overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, p));
  // Color Select's Tolerance drag reads out the value beside the press.
  if (pixel_edit_ && pixel_edit_->tolerance_drag && pixel_edit_->past_click_tolerance && !pixel_edit_->released) {
    const auto text = QStringLiteral("Tolerance %1%").arg(std::lround(pixel_options_.tolerance * 100));
    overlay.labels.push_back({core::transform_point(pixel_edit_->to_world, pixel_edit_->press), {14, -30},
                              rig_labels_.image(text, devicePixelRatioF())});
  }
  const bool brush = refine_ || pixel_options_.shape == core::PixelSelectionShape::paint;
  if (brush && !pixel_transform_active() && pointer_view_) {
    const auto inv = core::inverse(mapping);
    if (!inv) return;
    const auto p = core::transform_point(*inv, current_projection().view_to_world({pointer_view_->x(),pointer_view_->y()}));
    for (int i = 0; i <= 64; ++i) {
      const auto angle = i*2*std::numbers::pi/64;
      overlay.pixel_selection_gesture.push_back(core::transform_point(mapping, {p.x+std::cos(angle)*pixel_options_.diameter/2, p.y+std::sin(angle)*pixel_options_.diameter/2}));
    }
  }
}
} // namespace vecto::ui::windows
