// Canvas editing of graph-driven Corner Pins (docs/features/motion-tracking.md 4.8): the handles sit
// on the evaluated corners; a Surface Pin's corner drag edits the corner's placement on the surface
// (inverse homography of this frame's pin), keyed like any graph parameter; any other graph-driven
// pin is read-only on the canvas. Transform drags of surface-pinned artwork are refused with a
// status, because the surface places the artwork and a transform would have no visible effect.
#include "product_canvas.hpp"
#include "effect_handle_properties.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <algorithm>

namespace vecto::ui::windows {
namespace {
// The corners a Corner Pin handle moves: a corner alone, an edge midpoint both of its ends.
std::vector<std::size_t> moved_corners(TransformHandle handle) {
  const auto index = static_cast<std::size_t>(handle) - static_cast<std::size_t>(TransformHandle::corner_pin_0);
  if (index < 4) return {index};
  return {index - 4, (index - 3) % 4};
}
}  // namespace

bool ProductCanvas::corner_pin_graph_written(const core::EffectSelection& selection) const {
  const auto prefix = core::effect_animation_property(selection.effect, "corner_pin.");
  const auto strength = core::effect_animation_property(selection.effect, "corner_pin.strength");
  return std::ranges::any_of(editor_.node_graphs.graph_evaluation().writes, [&](const core::AnimationSample& write) {
    return write.owner == selection.definition && write.property.starts_with(prefix) && write.property != strength;
  });
}

std::optional<ProductCanvas::SurfacePinCornerDrag> ProductCanvas::surface_pin_corner_drag(const EffectHandleLayout& layout) const {
  if (!layout.corner_pin || !layout.corner_pin_graph || !editor_.session.selection().primary) return std::nullopt;
  const auto& shown = editor_.session.displayed_document();
  for (const auto& [ref, pin] : core::surface_pins(shown, *editor_.session.selection().primary)) {
    if (pin.effect != layout.selection.effect) continue;
    const auto* tag = core::node_graph(shown, ref);
    const auto uv = tag ? core::surface_pin_placements(*tag, pin) : std::nullopt;
    if (!uv) return std::nullopt;
    return SurfacePinCornerDrag{ref.owner, ref.tag, pin.placements, *uv,
                                core::corner_pin_quad(layout.effect.corner_pin, layout.source_bounds), layout.effect.corner_pin};
  }
  return std::nullopt;
}

bool ProductCanvas::corner_pin_handle_sample(core::EffectProperties& properties, core::Point delta) {
  const auto* entries = editor_.session.displayed_document().effects.effect_entries(handle_start_effect_selection_->definition, handle_start_effect_selection_->effect);
  if (!entries) return false;
  const auto current = std::ranges::find(*entries, handle_start_effect_selection_->effect, &core::EffectEntry::id);
  if (current == entries->end()) return false;
  if (surface_pin_drag_) {
    // The dragged corners' new placements, from the drag start's pin (absolute, so each sample
    // replaces the previous one inside the gesture's transaction).
    const auto& drag = *surface_pin_drag_;
    core::ActionResult result{true, {}};
    for (const auto corner : moved_corners(*active_handle_)) {
      const core::Point target{drag.placed[corner].x + delta.x, drag.placed[corner].y + delta.y};
      const auto uv = core::surface_pin_placement_for(drag.uv, drag.placed, target, core::corner_pin_lens(drag.pin));
      if (!uv) { result = {false, "That corner would lie beyond the surface's horizon"}; break; }
      for (std::size_t axis = 0; axis < 2 && result.ok; ++axis)
        result = editor_.node_graphs.edit_graph_values(
            {{drag.owner, core::graph_input_property(drag.tag, drag.placements[corner], axis)}}, axis ? uv->y : uv->x);
      if (!result.ok) break;
    }
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else submit_scene_and_overlays();
    return false;
  }
  properties.corner_pin = corner_pin_handle_patch(handle_start_effect_->corner_pin, current->corner_pin, *active_handle_,
      {delta.x, delta.y}, handle_modifiers_.testFlag(Qt::ShiftModifier));
  return *properties.corner_pin != core::CornerPinPatch{};
}

std::optional<std::vector<core::AnimationPropertyAddress>> ProductCanvas::corner_pin_graph_handle_addresses(
    TransformHandle handle) const {
  if (!is_corner_pin_handle(handle)) return std::nullopt;
  const auto layout = effect_handle_layout();
  if (!layout.corner_pin || !layout.corner_pin_graph) return std::nullopt;
  // A Surface Pin's handle keys its placements; another graph-driven pin offers no handle keys.
  std::vector<core::AnimationPropertyAddress> addresses;
  if (const auto drag = surface_pin_corner_drag(layout))
    for (const auto corner : moved_corners(handle))
      for (std::size_t axis = 0; axis < 2; ++axis)
        addresses.push_back({drag->owner, core::graph_input_property(drag->tag, drag->placements[corner], axis)});
  return addresses;
}

std::optional<core::ActionResult> ProductCanvas::reset_corner_pin_graph_handle(TransformHandle handle) {
  if (!is_corner_pin_handle(handle)) return std::nullopt;
  const auto layout = effect_handle_layout();
  if (!layout.corner_pin || !layout.corner_pin_graph) return std::nullopt;
  const auto drag = surface_pin_corner_drag(layout);
  if (!drag) return core::ActionResult{false, "A node graph drives this Corner Pin: edit its graph"};
  // Reset puts the handle's corners on the surface's own corners (Snap to Surface for them).
  auto result = editor_.session.begin_transaction("Reset Corner Pin Handle");
  for (const auto corner : moved_corners(handle))
    for (std::size_t axis = 0; axis < 2 && result.ok; ++axis) {
      const auto& unit = core::kSurfaceUnitCorners[corner];
      result = editor_.node_graphs.edit_graph_values(
          {{drag->owner, core::graph_input_property(drag->tag, drag->placements[corner], axis)}}, axis ? unit.y : unit.x);
    }
  if (result.ok) return editor_.session.commit_transaction();
  (void)editor_.session.cancel_transaction();
  return result;
}

bool ProductCanvas::refuse_pinned_transform() {
  const auto& document = editor_.session.document();
  for (const auto& id : document.hierarchy_roots(editor_.session.selection().ordered))
    if (!core::surface_pins(document, id).empty()) {
      status_changed_(QStringLiteral("Pinned to a surface, which places the artwork: select its Corner Pin FX and drag "
                                     "the corners on the surface, or remove the Surface Pin graph to transform it"));
      return true;
    }
  return false;
}
}  // namespace vecto::ui::windows
