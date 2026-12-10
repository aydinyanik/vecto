// Compatible cel replacement and weight transfer (rigging Stage 11e). Weights live in the
// bound artwork's own space, so a shared placement is their proven mapping.
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_rebind.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

ActionResult failure(std::string message) { return {false, std::move(message)}; }

// The drawn nodes of an artwork (its weight parts): itself, or its non-group descendants.
std::vector<Uuid> drawn_parts(const Document& document, const Uuid& root) {
  std::vector<Uuid> result, pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    const auto* bend = document.find_bend(id);
    if (bend) continue;
    if (!document.find_group(id)) result.push_back(id);
    if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return result;
}

bool same_place(const Document& shown, const Uuid& a, const Uuid& b) {
  const auto wa = shown.world_matrix(a), wb = shown.world_matrix(b);
  if (!wa || !wb) return false;
  const auto near = [](double x, double y) { return std::abs(x - y) <= 1e-6 * std::max({1.0, std::abs(x), std::abs(y)}); };
  return near(wa->a, wb->a) && near(wa->b, wb->b) && near(wa->c, wb->c) && near(wa->d, wb->d) && near(wa->tx, wb->tx) &&
         near(wa->ty, wb->ty);
}

// The source part a target part takes weights from: the same name, else the only one.
const RigPartWeights* source_part(const Document& document, const RigBindingWeights& source, const Uuid& part) {
  for (const auto& candidate : source.parts)
    if (document.name_of(candidate.part) == document.name_of(part)) return &candidate;
  return source.parts.size() == 1 ? &source.parts.front() : nullptr;
}

std::optional<Uuid> host_of(const Document& document, const Uuid& binding) {
  const auto parent = document.parent_of(binding);
  return parent && !document.find_artboard(*parent) ? parent : std::nullopt;
}

}  // namespace

ActionResult DrawingLayerCommands::replace_bound_artwork() {
  if (editor_.session_.transaction) return failure("Finish the active edit before replacing artwork");
  const auto& doc = editor_.session_.document;
  const auto& selection = editor_.session_.selection.ordered;
  if (selection.size() != 2) return failure("Select the bound artwork, then the new artwork (last)");
  const auto old_art = selection.front(), new_art = selection.back();
  const auto bindings = selected_rig_bindings(doc, {old_art});
  if (bindings.empty()) return failure("The first selected artwork has no Rig Binding");
  if (!selected_rig_bindings(doc, {new_art}).empty()) return failure("The new artwork is already bound");
  const auto* board = doc.owning_artboard(old_art);
  if (!board || doc.owning_artboard(new_art) != board) return failure("Replace artwork on one artboard");
  const auto& shown = editor_.session.evaluated_document();
  const bool placed = same_place(shown, old_art, new_art);
  const auto parts = drawn_parts(doc, new_art);
  auto candidate = doc;
  for (const auto& id : bindings) {
    const auto* children = candidate.children_of(new_art);
    if (!candidate.hierarchy.move_hierarchy({id}, {board->id, new_art, children ? children->size() : 0}, false))
      return failure("The binding could not move to the new artwork");
    auto value = *candidate.find_bend(id);
    auto& rig = value.rig_binding;
    if (rig.weights) {
      // Painted weights follow matching parts when the placement matches; Rebind fills the rest.
      std::vector<RigPartWeights> kept;
      if (placed)
        for (const auto& part : parts)
          if (const auto* from = source_part(doc, *rig.weights, part)) {
            auto copy = *from;
            copy.part = part;
            kept.push_back(std::move(copy));
          }
      rig.weights = kept.empty() ? nullptr : make_rig_binding_weights(std::move(kept));
    }
    if (!candidate.replace_bend(id, std::move(value))) return failure("The binding could not be kept");
  }
  if (auto* object = candidate.mutable_object_of(old_art)) object->visibility = Visibility::off;
  RectangleEvaluator evaluator;
  (void)evaluator.evaluate_frame(candidate, editor_.timeline_.current_frame, board->id);
  const auto* sampled = evaluator.frame_document();
  if (!sampled) return failure("The new artwork could not be evaluated");
  if (auto problem = recapture_rig_bindings(candidate, *sampled, editor_.evaluation_.evaluator(), editor_.timeline_.current_frame,
                                                bindings); !problem.empty())
    return failure(problem);
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.session_.selection = {{new_art}, new_art, new_art};
  editor_.evaluate();
  editor_.push_history("Replace Bound Artwork", before);
  return {true, placed ? std::string{} : std::string("The new artwork is placed differently: it uses automatic weights")};
}

ActionResult DrawingLayerCommands::transfer_rig_weights() {
  if (editor_.session_.transaction) return failure("Finish the active edit before transferring weights");
  const auto& doc = editor_.session_.document;
  const auto& selection = editor_.session_.selection.ordered;
  if (selection.size() != 2) return failure("Select the source bound artwork, then the target (last)");
  const auto from = selected_rig_bindings(doc, {selection.front()}), to = selected_rig_bindings(doc, {selection.back()});
  if (from.size() != 1 || to.size() != 1 || from.front() == to.front()) return failure("Select two different Weighted bindings");
  const auto* source = doc.find_bend(from.front());
  const auto* target = doc.find_bend(to.front());
  const auto source_host = host_of(doc, from.front()), target_host = host_of(doc, to.front());
  if (!source || !target || !source_host || !target_host || source->rig_binding.method != RigBindingMethod::weighted ||
      target->rig_binding.method != RigBindingMethod::weighted || !source->rig_binding.weights || !target->rig_binding.weights)
    return failure("Both bindings need Weighted method and weights");
  // The target's Bones in its order, each found in the source's route.
  std::vector<std::size_t> order;
  for (const auto& bone : target->rig_binding.route) {
    const auto found = std::ranges::find(source->rig_binding.route, bone.bone, &RigBindingBone::bone);
    if (found == source->rig_binding.route.end()) return failure("The bindings follow different Bones");
    order.push_back(std::size_t(found - source->rig_binding.route.begin()));
  }
  if (!same_place(editor_.session.evaluated_document(), *source_host, *target_host))
    return failure("Weights transfer between artwork in one placement (a copy or a redrawn cel); move it to match first");
  std::vector<RigPartWeights> parts;
  std::size_t transferred = 0;
  for (const auto& part : target->rig_binding.weights->parts) {
    const auto* donor = source_part(doc, *source->rig_binding.weights, part.part);
    if (!donor) {
      parts.push_back(part);
      continue;
    }
    auto next = part;
    next.bones.clear();
    for (const auto index : order) next.bones.push_back(donor->bones[index]);
    next.mush = donor->mush;
    parts.push_back(std::move(next));
    ++transferred;
  }
  if (!transferred) return failure("No target part matches a source part by name");
  auto value = *target;
  value.rig_binding.weights = make_rig_binding_weights(std::move(parts));
  auto candidate = doc;
  if (!candidate.replace_bend(to.front(), std::move(value))) return failure("The weights could not be stored");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Transfer Weights", before);
  return {true, {}};
}

}  // namespace vecto::core
