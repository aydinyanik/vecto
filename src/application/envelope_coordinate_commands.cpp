// Envelope Coordinate Mode edits (TRACK-002; docs/features/motion-tracking.md 8.2, 8.3): the
// mode switch, which converts static corners so the content stays in place, and the mode-aware
// corner Reset. Both write through EditorCore::apply_edits per Envelope, so active tracks, Auto Key
// and disabled tracks follow the ordinary property rules, in one undo step.
#include "vecto/core/deformer_commands.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
// The values a mode switch converts with: the corners, the mode and the cage (Cage W, Cage H).
bool conversion_input(std::string_view property) {
  return property == kEnvelopeCoordinateMode || property == kBendWidth || property == kBendHeight ||
         std::ranges::find(kEnvelopeCornerProperties, property) != kEnvelopeCornerProperties.end();
}
// Whether one of them is keyed or written by a node graph on this frame: converting with this
// frame's values would keep this frame still and move the content on every other frame.
bool animated_corners(EditorCore& editor, const Uuid& envelope) {
  return std::ranges::any_of(editor.session_.document.composed_read_animation_tracks(), [&](const AnimationTrack& track) {
           return track.owner == envelope && conversion_input(track.property);
         }) ||
         std::ranges::any_of(editor.node_graphs.graph_evaluation().writes, [&](const AnimationSample& write) {
           return write.owner == envelope && conversion_input(write.property);
         });
}
std::vector<Uuid> envelopes(EditorCore& editor) {
  auto targets = editor.eligible_targets(kEnvelopeCoordinateMode, editor.session_.selection.ordered);
  std::erase_if(targets, [&](const Uuid& id) {
    const auto* bend = editor.session_.document.find_bend(id);
    return !bend || bend->kind != DeformerKind::envelope;
  });
  return targets;
}
}  // namespace

ActionResult DeformerCommands::set_envelope_coordinate_mode(EnvelopeCoordinateMode mode, std::size_t& kept) {
  kept = 0;
  if (editor_.session_.transaction) return {false, "a separate edit transaction is already active"};
  const auto targets = envelopes(editor_);
  if (targets.empty()) return {false, "Select an Envelope"};
  const auto before = editor_.snapshot();
  // The corners as this frame shows them (sampled, graph writes included): what must not move.
  const Document shown = editor_.session.displayed_document();
  bool changed{};
  for (const auto& id : targets) {
    const auto* bend = shown.find_bend(id);
    if (!bend) continue;
    std::vector<PropertyEdit> edits{{std::string(kEnvelopeCoordinateMode), std::string(envelope_coordinate_mode_name(mode))}};
    if (bend->envelope_coordinate_mode != mode) {
      // Static corners are converted so the content stays in place (8.3). Keyed or graph-driven
      // corners keep their values: their curves and graph inputs are never converted silently.
      std::vector<PropertyEdit> corners;
      if (!animated_corners(editor_, id)) {
        const auto local = envelope_local_corners(*bend);
        for (std::size_t i = 0; i < 4; ++i) {
          const auto stored = envelope_stored_corner(mode, bend->width, bend->height, local[i]);
          if (!stored) { corners.clear(); break; }  // a degenerate cage cannot normalize
          corners.push_back({std::string(kEnvelopeCornerProperties[i * 2]), stored->x});
          corners.push_back({std::string(kEnvelopeCornerProperties[i * 2 + 1]), stored->y});
        }
      }
      if (corners.empty()) ++kept;
      edits.insert(edits.end(), corners.begin(), corners.end());
    }
    const auto result = editor_.apply_edits(edits, {id});
    if (!result.ok) { editor_.restore(before); return result; }
    changed = true;
  }
  if (changed && !(before.document == editor_.session_.document))
    editor_.push_history("Edit Envelope Coordinates", before);
  return {true, {}};
}

ActionResult DeformerCommands::reset_envelope_corner(std::size_t component) {
  if (component >= kEnvelopeCornerProperties.size()) return {false, "Envelope corner is invalid"};
  if (editor_.session_.transaction) return {false, "a separate edit transaction is already active"};
  const auto targets = envelopes(editor_);
  if (targets.empty()) return {false, "Select an Envelope"};
  const auto before = editor_.snapshot();
  // The sampled mode and cage of this frame decide each Envelope's rest value.
  const Document shown = editor_.session.displayed_document();
  for (const auto& id : targets) {
    const auto* bend = shown.find_bend(id);
    if (!bend) continue;
    const auto rest = envelope_rest_corner(bend->envelope_coordinate_mode, bend->width, bend->height, component / 2);
    const auto result = editor_.apply_edits({{std::string(kEnvelopeCornerProperties[component]), component % 2 ? rest.y : rest.x}}, {id});
    if (!result.ok) { editor_.restore(before); return result; }
  }
  if (!(before.document == editor_.session_.document)) editor_.push_history("Reset Envelope Corner", before);
  return {true, {}};
}
}  // namespace vecto::core
