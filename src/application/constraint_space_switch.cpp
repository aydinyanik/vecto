// Space switching on Parent tags (painting-and-animation.md Stage 10d): a Parent tag's
// targets are the spaces its owner can follow, besides its own hierarchy parent (the tag
// at Strength 0). A switch holds the pose; while animating, Step keys hold each space
// until the next switch and the frame before keeps the previous space.
#include "vecto/core/constraint_commands.hpp"

#include "constraint_offsets.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rig_poses.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {

ConstraintSpace ConstraintCommands::space(const Uuid& id) const {
  const auto* tag = editor_.session.displayed_document().object_constraints.tag(id);
  if (!tag || tag->kind != ObjectConstraintKind::parent) return {std::nullopt, true};
  if (!tag->enabled || tag->strength <= 1e-6) return {};
  const auto weighted = [](const ConstraintTarget& target) { return target.weight > 1e-9; };
  if (tag->strength < 1 - 1e-6 || std::ranges::count_if(tag->targets, weighted) != 1) return {std::nullopt, true};
  return {std::ranges::find_if(tag->targets, weighted)->id, false};
}

ActionResult ConstraintCommands::switch_space(const Uuid& id, const Uuid& entry) {
  if (editor_.session_.transaction) return {false, "Finish the active edit first"};
  const auto& document = editor_.session_.document;
  const auto& shown = editor_.session.displayed_document();
  const auto* tag = document.object_constraints.tag(id);
  const auto owner = document.object_constraints.owner_of_tag(id);
  const auto& states = editor_.frame.constraint_tags();
  const auto* state = constraint_tag_state(states, id);
  if (!tag || !owner || !state || tag->kind != ObjectConstraintKind::parent) return {false, "Select a Parent constraint"};
  const auto current = space(id);
  if (!current.blended && current.target.value_or(Uuid{}) == entry) return {true, {}};
  const double frame = editor_.timeline_.current_frame;
  // The values the switch replaces, as the frame before samples them.
  auto previous = document;
  apply_animation_samples(previous, sample_animation_frame(document, frame - 1), previous.mutation_revision() + 1, {});
  std::vector<std::pair<Uuid, std::string>> written;
  std::vector<PropertyEdit> edits;
  const auto before = editor_.snapshot();
  const auto failed = [&](ActionResult result) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  };
  if (!entry.empty()) {
    // Follow one target: its offset holds the current pose; the others weigh nothing.
    const auto found = std::ranges::find(tag->targets, entry, &ConstraintTarget::id);
    if (found == tag->targets.end()) return {false, "The space's target no longer exists"};
    const auto held = held_offset(shown, *owner, state->solved, *tag, *found, state);
    if (!held) return {false, "Pick this target's object first"};
    for (const auto& target : tag->targets)
      edits.push_back({constraint_target_address(id, target.id, kConstraintWeight), target.id == entry ? 1.0 : 0.0});
    offset_edits(edits, id, *held);
  } else {
    // The own hierarchy parent: the owner's transform shows the current pose once the tag
    // is off; the owner's other tags then reproduce it (direct_transform).
    const auto local = direct_transform(editor_, *owner, {id});
    if (!local) return {false, "The constrained pose has no channel form"};
    const std::vector<PropertyEdit> own{{std::string(kTransformPositionX), local->position.x},
                                        {std::string(kTransformPositionY), local->position.y},
                                        {std::string(kTransformRotation), local->rotation},
                                        {std::string(kTransformScaleX), local->scale.x},
                                        {std::string(kTransformScaleY), local->scale.y}};
    if (const auto result = editor_.apply_edits(own, {*owner}); !result.ok) return failed(result);
    for (const auto& edit : own) written.emplace_back(*owner, edit.id);
  }
  edits.push_back({constraint_tag_address(id, kConstraintStrength), entry.empty() ? 0.0 : 1.0});
  if (const auto result = apply_properties(edits); !result.ok) return failed(result);
  for (const auto& edit : edits) written.emplace_back(*owner, edit.id);
  // Keyed spaces hold: Step keys at the switch, and the frame before keeps the old values.
  auto candidate = editor_.session_.document;
  for (const auto& [object, address] : written) {
    const auto* track = candidate.find_container_animation_track(object, address);
    if (!track || !track->enabled) continue;
    const auto at = [&](double when) {
      return std::ranges::find_if(track->keys, [&](const AnimationKey& key) { return std::abs(key.frame - when) < 1e-6; });
    };
    const auto key = at(frame);
    if (key == track->keys.end()) continue;
    const auto value = key->value;
    const bool space_value = constraint_tag_property(address);
    const bool hold = at(frame - 1) == track->keys.end();
    const auto old = hold ? animation_base_value(previous, object, address) : std::nullopt;
    if (space_value && !candidate.upsert_animation_key(object, address, frame, value, AnimationInterpolation::step))
      return failed({false, "The space key could not be written"});
    if (old && rig_pose_value_differs(*old, value) &&
        !candidate.upsert_animation_key(object, address, frame - 1, *old, AnimationInterpolation::step))
      return failed({false, "The previous space could not be held"});
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Switch Space", before);
  return {true, {}};
}

}  // namespace vecto::core
