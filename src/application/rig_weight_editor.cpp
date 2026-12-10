#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/rig_weight_mirror.hpp"
#include "vecto/core/rig_weight_paint.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "rig_weight_capture.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

const BendIntent* weighted_binding(const Document& doc, const Uuid& id) {
  const auto* bend = doc.find_bend(id);
  return bend && bend->kind == DeformerKind::rig_binding && bend->rig_binding.method == RigBindingMethod::weighted
      ? bend : nullptr;
}

// Selected Weighted bindings, or those directly under selected artwork.
std::vector<Uuid> selected_weighted(const Document& doc, std::span<const Uuid> selection) {
  std::vector<Uuid> result;
  for (const auto& id : selection) {
    if (weighted_binding(doc, id)) { result.push_back(id); continue; }
    if (const auto* children = doc.children_of(id))
      for (const auto& child : *children)
        if (weighted_binding(doc, child)) result.push_back(child);
  }
  return result;
}
}  // namespace

ActionResult DrawingLayerCommands::reset_rig_weights(const std::optional<std::pair<Uuid, Uuid>>& only) {
  if (editor_.session_.transaction) return failure("Finish the active edit before resetting weights");
  const auto& doc = editor_.session_.document;
  const auto bindings = only ? std::vector<Uuid>{only->first} : selected_weighted(doc, editor_.session_.selection.ordered);
  if (bindings.empty()) return failure("Select a Weighted Rig Binding or its artwork");
  auto candidate = doc;
  for (const auto& id : bindings) {
    const auto* bend = weighted_binding(doc, id);
    const auto parent = doc.parent_of(id);
    if (!bend || !parent) return failure("Select a Weighted Rig Binding or its artwork");
    if (doc.effective_lock(id, LockScope::full_branch)) return failure("The Rig Binding is locked");
    auto value = *bend;
    auto captured = capture_rig_weights(doc, editor_.evaluation_.evaluator(), editor_.timeline.current_frame(), *parent, value.rig_binding.route, id);
    if (!captured.weights) return failure(captured.problem);
    if (only) {
      const auto* part = captured.weights->part(only->second);
      if (!part) return failure("That part has nothing visible to weight");
      value.rig_binding.weights = value.rig_binding.weights ? replace_rig_part_weights(*value.rig_binding.weights, *part)
                                                            : make_rig_binding_weights({*part});
    } else {
      value.rig_binding.weights = std::move(captured.weights);
    }
    if (!candidate.replace_bend(id, std::move(value))) return failure("The weights could not be reset");
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(only ? "Reset Part Weights" : "Reset Weights", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::mirror_rig_weights(bool to_right) {
  if (editor_.session_.transaction) return failure("Finish the active edit before mirroring weights");
  const auto& doc = editor_.session_.document;
  const auto bindings = selected_weighted(doc, editor_.session_.selection.ordered);
  if (bindings.empty()) return failure("Select a Weighted Rig Binding or its artwork");
  auto candidate = doc;
  for (const auto& id : bindings) {
    const auto* bend = weighted_binding(doc, id);
    if (doc.effective_lock(id, LockScope::full_branch)) return failure("The Rig Binding is locked");
    if (!bend->rig_binding.weights) return failure("The binding has no weights; Rebind to weight it");
    const auto& weights = *bend->rig_binding.weights;
    const auto mirror = rig_weight_mirror(doc, bend->rig_binding);
    for (std::size_t bone = 0; bone < mirror.partners.size(); ++bone)
      if (!mirror.partners[bone])
        return failure("\"" + std::string(doc.name_of(bend->rig_binding.route[bone].bone)) +
                       "\" has no partner on the other side; use Make Symmetric, or line the Bones up");
    std::vector<RigPartWeights> parts;
    parts.reserve(weights.parts.size());
    for (const auto& part : weights.parts) {
      // A node reads its own part's artwork, or the part that sits across from it.
      const auto source = [&](Point at) -> const RigPartWeights* {
        if (rig_part_covers(part, at)) return &part;
        for (const auto& other : weights.parts)
          if (rig_part_covers(other, at)) return &other;
        return nullptr;
      };
      RigWeightStroke bones(part, 0, RigWeightPaintMode::add);
      bones.mirror_from(mirror.axis, to_right, mirror.partners, source);
      auto result = bones.result();
      if (!part.mush.empty()) {
        RigWeightStroke mask(result, part.bones.size(), RigWeightPaintMode::add);
        mask.mirror_from(mirror.axis, to_right, mirror.partners, source);
        result = mask.result();
      }
      parts.push_back(std::move(result));
    }
    auto value = *bend;
    value.rig_binding.weights = make_rig_binding_weights(std::move(parts));
    if (!candidate.replace_bend(id, std::move(value))) return failure("The weights could not be mirrored");
  }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Mirror Weights", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::stream_rig_weights(const Uuid& binding, RigPartWeights part, bool evaluate) {
  if (!editor_.session_.transaction) return failure("Weight painting requires an active transaction");
  auto& doc = editor_.session_.document;
  const auto* bend = weighted_binding(doc, binding);
  if (!bend || !bend->rig_binding.weights) return failure("The Weighted Rig Binding is unavailable");
  if (doc.effective_lock(binding, LockScope::full_branch)) return failure("The Rig Binding is locked");
  if (part.bones.size() != bend->rig_binding.route.size()) return failure("The weights do not match the binding's Bones");
  auto value = *bend;
  value.rig_binding.weights = replace_rig_part_weights(*value.rig_binding.weights, std::move(part));
  if (!doc.replace_bend(binding, std::move(value))) return failure("The weight edit was rejected");
  if (!evaluate) return {true, {}};
  editor_.evaluation_.set_quality(EvaluationQuality::interactive);
  editor_.evaluate();
  return {true, {}};
}

ActionResult DrawingLayerCommands::assign_rig_weights(const Uuid& binding, const Uuid& part_id, std::size_t bone,
                                                      double value, const std::optional<Uuid>& selection, double radius,
                                                      double hardness) {
  if (editor_.session_.transaction) return failure("Finish the active edit before assigning weights");
  const auto& doc = editor_.session_.document;
  const auto* bend = weighted_binding(doc, binding);
  if (!bend || !bend->rig_binding.weights) return failure("Select a Weighted Rig Binding");
  if (doc.effective_lock(binding, LockScope::full_branch)) return failure("The Rig Binding is locked");
  // One past the last Bone assigns the Delta Mush mask.
  if (bone > bend->rig_binding.route.size()) return failure("Pick a Bone of the binding");
  const auto* part = bend->rig_binding.weights->part(part_id);
  if (!part) return failure("This part has no weights; Rebind to weight it");
  std::vector<RigWeightDab> stamps;
  if (selection) {
    // The selection's anchors where the part rests, in the binding's space.
    const auto& shown = editor_.session.evaluated_document();
    const auto* path = shown.find_path(part_id);
    const PointSelectionTag* tag = nullptr;
    if (path)
      if (const auto found = std::ranges::find(path->point_selection_tags, *selection, &PointSelectionTag::id);
          found != path->point_selection_tags.end()) tag = &*found;
    const auto part_world = shown.world_matrix(part_id), binding_world = shown.world_matrix(binding);
    const auto to_space = binding_world ? inverse(*binding_world) : std::nullopt;
    if (!tag) return failure("The Point Selection no longer exists");
    if (!part_world || !to_space) return failure("The artwork has a singular transform");
    if (!(radius > 0)) return failure("Set a brush radius to assign around the selected points");
    const auto local_to_space = compose(*to_space, *part_world);
    for (const auto& contour : path->contours)
      for (const auto& anchor : contour.anchors)
        if (tag->contains(anchor.id))
          stamps.push_back({transform_point(local_to_space, anchor.position), radius, hardness, 1, 1});
    if (stamps.empty()) return failure("The Point Selection is empty");
  }
  RigWeightStroke stroke(*part, bone, RigWeightPaintMode::add);
  if (!stroke.valid()) return failure("This part has no weights; Rebind to weight it");
  stroke.assign(std::clamp(value, 0.0, 1.0), stamps);
  auto next = *bend;
  next.rig_binding.weights = replace_rig_part_weights(*next.rig_binding.weights, stroke.result());
  auto candidate = doc;
  if (!candidate.replace_bend(binding, std::move(next))) return failure("The weights could not be assigned");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Assign Weights", before);
  return {true, {}};
}
}  // namespace vecto::core
