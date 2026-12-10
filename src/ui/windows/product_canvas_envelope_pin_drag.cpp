// Canvas editing of graph-driven Envelopes (docs/features/motion-tracking.md 4.8, 8.2, 9; the Corner
// Pin rule of product_canvas_corner_pin_drag.cpp): the corner handles sit on the evaluated (graph-
// written) corners; on an Envelope a Surface Pin drives (Pin to Surface · Envelope, Follow Surface) a
// corner drag edits that corner's placement on the surface (the inverse of this frame's surface
// homography), one undo step, keyed like any graph parameter (Auto Key, keyed placements); handle keys
// and Reset key or reset the placement. Any other graph-driven Envelope is read-only on the canvas
// (hollow handles, refused drags and keys). A drag never writes the hidden base corners.
#include "product_canvas.hpp"
#include "coordinate_mode_row.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_surface.hpp"

#include <algorithm>

namespace vecto::ui::windows {
namespace {
std::optional<std::size_t> envelope_handle_index(TransformHandle handle) {
  switch (handle) {
    case TransformHandle::bend_strength: return 0;
    case TransformHandle::deformer_secondary: return 1;
    case TransformHandle::deformer_tertiary: return 2;
    case TransformHandle::deformer_quaternary: return 3;
    default: return std::nullopt;
  }
}
}  // namespace

bool ProductCanvas::envelope_graph_written(const core::Uuid& envelope) const {
  return std::ranges::any_of(editor_.node_graphs.graph_evaluation().writes, [&](const core::AnimationSample& write) {
    return write.owner == envelope && (write.property == core::kEnvelopeCoordinateMode ||
                                       std::ranges::find(core::kEnvelopeCornerProperties, write.property) !=
                                           core::kEnvelopeCornerProperties.end());
  });
}

std::optional<ProductCanvas::EnvelopePinDrag> ProductCanvas::envelope_pin_corner_drag(const core::Uuid& envelope) const {
  const auto& shown = editor_.session.displayed_document();
  const auto* bend = shown.find_bend(envelope);
  if (!bend || bend->kind != core::DeformerKind::envelope) return std::nullopt;
  for (const auto& [ref, pin] : core::surface_pins(shown, envelope)) {
    if (!pin.envelope) continue;
    const auto* tag = core::node_graph(shown, ref);
    const auto uv = tag ? core::surface_pin_placements(*tag, pin) : std::nullopt;
    if (!uv) return std::nullopt;
    return EnvelopePinDrag{ref.owner, ref.tag, pin.placements, *uv, shown_envelope_corners(editor_, *bend)};
  }
  return std::nullopt;
}

bool ProductCanvas::begin_envelope_graph_drag(const core::BendIntent& envelope) {
  envelope_pin_drag_.reset();
  if (envelope.kind != core::DeformerKind::envelope || !envelope_graph_written(envelope.id)) return true;
  envelope_pin_drag_ = envelope_pin_corner_drag(envelope.id);
  if (envelope_pin_drag_) return true;
  status_changed_(QStringLiteral("A node graph drives this Envelope: edit its graph to change the corners"));
  return false;
}

void ProductCanvas::envelope_handle_sample(const core::BendIntent& deformer, std::size_t handle_index, core::Point sample_local) {
  if (handle_index >= 4) return;
  core::ActionResult result{true, {}};
  if (envelope_pin_drag_) {
    // The corner's new placement, from the drag start's corners (absolute, so each sample replaces
    // the previous one inside the gesture's transaction); the grab offset is kept.
    const auto& drag = *envelope_pin_drag_;
    const core::Point target{drag.placed[handle_index].x + sample_local.x - handle_start_pointer_local_.x,
                             drag.placed[handle_index].y + sample_local.y - handle_start_pointer_local_.y};
    const auto uv = core::surface_pin_placement_for(drag.uv, drag.placed, target);
    if (!uv) result = {false, "That corner would lie beyond the surface's horizon"};
    for (std::size_t axis = 0; axis < 2 && result.ok; ++axis)
      result = editor_.node_graphs.edit_graph_values(
          {{drag.owner, core::graph_input_property(drag.tag, drag.placements[handle_index], axis)}}, axis ? uv->y : uv->x);
  } else {
    // The stored value under the sampled mode: a cage fraction, or the local position itself.
    const auto stored = deformer.envelope_coordinate_mode == core::EnvelopeCoordinateMode::destinations
        ? sample_local
        : core::Point{sample_local.x / std::max(1.0, deformer.width), sample_local.y / std::max(1.0, deformer.height)};
    result = editor_.properties.stream_properties({
        {std::string(core::kEnvelopeCornerProperties[handle_index * 2]), stored.x},
        {std::string(core::kEnvelopeCornerProperties[handle_index * 2 + 1]), stored.y}});
  }
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else submit_scene_and_overlays();
}

bool ProductCanvas::envelope_handles_read_only(const core::Uuid& envelope) const {
  return envelope_graph_written(envelope) && !envelope_pin_corner_drag(envelope);
}

std::optional<std::vector<core::AnimationPropertyAddress>> ProductCanvas::envelope_graph_handle_addresses(
    const core::Uuid& envelope, TransformHandle handle) const {
  const auto index = envelope_handle_index(handle);
  if (!index || !envelope_graph_written(envelope)) return std::nullopt;
  // A Surface Pin's handle keys its corner's placement; another graph-driven Envelope offers no keys.
  std::vector<core::AnimationPropertyAddress> addresses;
  if (const auto drag = envelope_pin_corner_drag(envelope))
    for (std::size_t axis = 0; axis < 2; ++axis)
      addresses.push_back({drag->owner, core::graph_input_property(drag->tag, drag->placements[*index], axis)});
  return addresses;
}

std::optional<core::ActionResult> ProductCanvas::reset_envelope_graph_handle(const core::Uuid& envelope, TransformHandle handle) {
  const auto index = envelope_handle_index(handle);
  if (!index || !envelope_graph_written(envelope)) return std::nullopt;
  const auto drag = envelope_pin_corner_drag(envelope);
  if (!drag) return core::ActionResult{false, "A node graph drives this Envelope: edit its graph"};
  // Reset puts the corner on the surface's own corner (Snap to Surface for that corner).
  auto result = editor_.session.begin_transaction("Reset Envelope Handle");
  const auto& unit = core::kSurfaceUnitCorners[*index];
  for (std::size_t axis = 0; axis < 2 && result.ok; ++axis)
    result = editor_.node_graphs.edit_graph_values(
        {{drag->owner, core::graph_input_property(drag->tag, drag->placements[*index], axis)}}, axis ? unit.y : unit.x);
  if (result.ok) return editor_.session.commit_transaction();
  (void)editor_.session.cancel_transaction();
  return result;
}
}  // namespace vecto::ui::windows
