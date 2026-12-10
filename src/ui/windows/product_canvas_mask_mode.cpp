#include "product_canvas.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

namespace vecto::ui::windows {

bool ProductCanvas::selected_masks_only() const {
  const auto& selected = editor_.session.selection().ordered;
  const auto& document = editor_.session.document();
  return !selected.empty() && std::ranges::all_of(selected, [&](const core::Uuid& id) {
    return document.masks.find(id) != nullptr;
  });
}

bool ProductCanvas::selected_raster_only() const {
  const auto& selected = editor_.session.selection().ordered;
  const auto& document = editor_.session.document();
  return !selected.empty() && std::ranges::all_of(selected, [&](const core::Uuid& id) {
    return document.raster.find_image(id) || document.raster.find_paint_layer(id);
  });
}

// The feather handle sits on the right edge of the Mask's coverage frame, a quarter of
// the way down (clear of the box's resize handles), offset outward by its Feather.
auto ProductCanvas::mask_feather_layout() const -> MaskFeatherLayout {
  MaskFeatherLayout layout;
  const auto& selection = editor_.session.selection();
  if (!editor_.masks.mask_mode() || selection.ordered.size() != 1 || !selection.primary) return layout;
  const auto& document = editor_.session.displayed_document();
  const auto* mask = document.masks.find(*selection.primary);
  const auto& proxies = editor_.frame.scene().manipulation_proxies;
  const auto proxy = std::ranges::find(proxies, *selection.primary, &core::ManipulationProxy::owner);
  if (!mask || proxy == proxies.end()) return layout;
  const auto inverse = core::inverse(proxy->world_matrix);
  if (!inverse) return layout;
  const auto& b = proxy->local_bounds;
  const auto& world = proxy->world_matrix;
  layout.visible = true;
  layout.local_edge = {b.x + b.width, b.y + b.height * 0.25};
  layout.world_edge = core::transform_point(world, layout.local_edge);
  layout.world_handle = core::transform_point(world,
      {layout.local_edge.x + core::effective_mask_settings(document, *mask).feather, layout.local_edge.y});
  layout.world_frame = {core::transform_point(world, {b.x, b.y}), core::transform_point(world, {b.x + b.width, b.y}),
                        core::transform_point(world, {b.x + b.width, b.y + b.height}),
                        core::transform_point(world, {b.x, b.y + b.height})};
  layout.world_inverse = *inverse;
  return layout;
}

std::optional<TransformHandle> ProductCanvas::hit_mask_feather_handle(QPointF point) const {
  const auto layout = mask_feather_layout();
  if (!layout.visible ||
      editor_.session.document().effective_lock(*editor_.session.selection().primary, core::LockScope::transform))
    return std::nullopt;
  const auto view = current_projection().world_to_view(layout.world_handle);
  if (QRectF(view.x - 12.0, view.y - 12.0, 24.0, 24.0).contains(point)) return TransformHandle::mask_feather;
  return std::nullopt;
}

bool ProductCanvas::begin_mask_feather_drag(TransformHandle handle, QPointF) {
  if (handle != TransformHandle::mask_feather) return false;
  const auto layout = mask_feather_layout();
  if (!layout.visible || !editor_.session.begin_transaction("Mask Feather").ok) return true;
  active_handle_ = handle;
  gesture_updates_.begin_gesture();
  handle_start_projection_ = current_projection();
  mask_feather_inverse_ = layout.world_inverse;
  mask_feather_edge_ = layout.local_edge;
  return true;
}

bool ProductCanvas::apply_mask_feather_sample(QPointF point) {
  if (!active_handle_ || *active_handle_ != TransformHandle::mask_feather) return false;
  const auto world = handle_start_projection_.view_to_world({point.x(), point.y()});
  const auto local = core::transform_point(mask_feather_inverse_, world);
  const auto result = editor_.properties.stream_properties(
      {{std::string(core::kMaskObjectFeather), std::max(0.0, local.x - mask_feather_edge_.x)}});
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else submit_scene_and_overlays();
  return true;
}

std::optional<renderer::CanvasOverlay> ProductCanvas::mask_feather_overlay() const {
  const auto layout = mask_feather_layout();
  if (!layout.visible) return std::nullopt;
  auto overlay = base_canvas_overlay();
  overlay.world_quad = layout.world_frame;
  overlay.show_extrude_handles = true;
  overlay.extrude_hovered = hovered_handle_ && *hovered_handle_ == TransformHandle::mask_feather;
  overlay.extrude_center = layout.world_edge;
  overlay.extrude_handle = layout.world_handle;
  return overlay;
}

namespace {
core::MaskCommands::MattePick matte_pick(Qt::KeyboardModifiers modifiers) {
  if (modifiers.testFlag(Qt::AltModifier)) return core::MaskCommands::MattePick::remove;
  if (modifiers.testFlag(Qt::ShiftModifier)) return core::MaskCommands::MattePick::add;
  return core::MaskCommands::MattePick::replace;
}
}  // namespace

// The selected Masks, in Mask mode with the selection tools, when every one reads a
// Cryptomatte layer; empty otherwise.
std::vector<core::Uuid> ProductCanvas::cryptomatte_pick_masks() const {
  if (!editor_.masks.mask_mode() || !selected_masks_only() || pen_tool_active_ || pencil_tool_active_ ||
      blob_brush_tool_active_ || knife_tool_active_ || twirl_tool_active_ || shape_builder_tool_active_ ||
      primitive_tool_kind_ || text_tool_active_ || artistic_text_tool_active_ || fill_tool_active_ ||
      node_tool_active_ || corner_tool_active_ || stroke_width_tool_active_)
    return {};
  const auto& document = editor_.session.displayed_document();
  const auto& selected = editor_.session.selection().ordered;
  const bool all = std::ranges::all_of(selected, [&](const core::Uuid& id) {
    const auto* mask = document.masks.find(id);
    return mask && core::effective_mask_settings(document, *mask).interpretation == core::MaskInterpretation::cryptomatte;
  });
  return all ? selected : std::vector<core::Uuid>{};
}

bool ProductCanvas::cryptomatte_pick_press(QPointF point, Qt::KeyboardModifiers modifiers, Qt::MouseButton button) {
  if (button != Qt::LeftButton || hit_mask_feather_handle(point)) return false;
  const auto masks = cryptomatte_pick_masks();
  if (masks.empty()) return false;
  const auto world = current_projection().view_to_world({point.x(), point.y()});
  const auto name = editor_.masks.cryptomatte_name_at(editor_.frame.scene(), masks.front(), world);
  cryptomatte_hover_.reset();
  // Outside the layer's objects a click selects as usual (empty canvas deselects).
  if (!name) return false;
  const auto result = editor_.masks.pick_matte(masks, *name, matte_pick(modifiers));
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();  // The inspector's Mattes row and Matte List follow the pick.
  return true;
}

void ProductCanvas::cryptomatte_pick_hover(QPointF point, Qt::KeyboardModifiers modifiers) {
  const auto masks = cryptomatte_pick_masks();
  std::optional<std::string> name;
  if (!masks.empty() && !hit_mask_feather_handle(point))
    name = editor_.masks.cryptomatte_name_at(editor_.frame.scene(), masks.front(),
                                              current_projection().view_to_world({point.x(), point.y()}));
  const auto pick = matte_pick(modifiers);
  // Leaving Mask mode or changing the selection clears the preview elsewhere: re-preview then.
  if (name == cryptomatte_hover_ && int(pick) == cryptomatte_hover_pick_ &&
      editor_.masks.matte_previewing() == name.has_value())
    return;
  cryptomatte_hover_ = name;
  cryptomatte_hover_pick_ = int(pick);
  if (name) {
    const auto action = pick == core::MaskCommands::MattePick::remove ? QStringLiteral("Click removes")
        : pick == core::MaskCommands::MattePick::add ? QStringLiteral("Click adds") : QStringLiteral("Click mattes");
    status_changed_(QStringLiteral("%1 %2 (Shift adds, Alt removes)").arg(action, QString::fromStdString(*name)));
  }
  // Hovering never unpicks: the object under the pointer lights up beside the current mattes
  // (Alt shows what a removal leaves). The click itself still replaces, adds or removes.
  const auto shown = pick == core::MaskCommands::MattePick::remove ? pick : core::MaskCommands::MattePick::add;
  if (editor_.masks.preview_matte(masks, name, shown)) submit_scene_and_overlays();
}

void ProductCanvas::cryptomatte_pick_cancel() {
  if (!cryptomatte_hover_) return;
  cryptomatte_hover_.reset();
  if (editor_.masks.preview_matte(editor_.session.selection().ordered, std::nullopt,
                                  core::MaskCommands::MattePick::replace))
    submit_scene_and_overlays();
}

}  // namespace vecto::ui::windows
