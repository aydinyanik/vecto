// GAME-040: document-only rows of the full export report
// (docs/plans/game-character-runtime/export-classification.md): the features the planner gave no
// row before, or a generic one. The bake passes that make the Baked rows true are in
// game_character_bake.cpp.
#include "vecto/application/game_character_bake.hpp"

#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/retarget_map.hpp"

#include <algorithm>

namespace vecto::application {
namespace {
using core::ConstraintTag;
using core::Document;
using core::ObjectConstraintKind;
using core::Uuid;
using Status = GameCharacterStatus;

std::string in_quotes(std::string_view name) { return "‘" + std::string(name) + "’"; }

bool targets_subtree(const core::AnimationClip& clip, const std::unordered_set<std::string>& subtree) {
  return std::ranges::any_of(clip.bindings, [&](const core::AnimationClipBinding& binding) {
    return subtree.contains(binding.target.text());
  });
}

bool layer_moves_subtree(const Document& document, const core::AnimationLayer& layer,
                         const std::unordered_set<std::string>& subtree) {
  const bool keyed = std::ranges::any_of(layer.tracks, [&](const core::AnimationTrack& track) {
    return track.enabled && !track.keys.empty() && subtree.contains(track.owner.text());
  });
  return keyed || std::ranges::any_of(document.animation_clips(), [&](const core::AnimationClip& clip) {
           return clip.layer == layer.id && targets_subtree(clip, subtree);
         });
}

// A chain poses this object: it owns an enabled IK or Spring Chain, or is one of its Bones.
bool moved_by_chain(const Document& document, const Uuid& owner) {
  for (const auto& stack : document.object_constraints.all())
    for (const auto& tag : stack.tags) {
      if (!tag.enabled || !core::constraint_kind_is_chain(tag.kind)) continue;
      if (stack.owner == owner) return true;
      if (std::ranges::count(core::constraint_chain_bones(document, stack.owner, tag), owner) > 0) return true;
    }
  return false;
}

std::string_view baked_kind_name(ObjectConstraintKind kind) noexcept {
  switch (kind) {
    case ObjectConstraintKind::track: return "Track";
    case ObjectConstraintKind::stabilize: return "Stabilize";
    case ObjectConstraintKind::landmark: return "Landmark";
    case ObjectConstraintKind::attach: return "Attach";
    default: return "Constraint";
  }
}

}  // namespace

bool game_character_baked_tag_kind(ObjectConstraintKind kind) noexcept {
  using enum ObjectConstraintKind;
  return kind == track || kind == stabilize || kind == landmark || kind == attach;
}

std::vector<Uuid> game_character_baked_tags(const Document& document, const Uuid& owner) {
  const auto* stack = document.object_constraints.find(owner);
  if (!stack) return {};
  const bool baked = std::ranges::any_of(stack->tags, [](const ConstraintTag& tag) {
    return tag.enabled && game_character_baked_tag_kind(tag.kind);
  });
  if (!baked) return {};
  // Bake Transforms bakes an object's tags together (rig_bake.hpp); a chain bakes apart.
  std::vector<Uuid> tags;
  for (const auto& tag : stack->tags)
    // Poses stay a pose set (GAME-022); Bake Transforms leaves them to Apply Pose too.
    if (tag.enabled && !core::constraint_kind_is_chain(tag.kind) && tag.kind != ObjectConstraintKind::poses)
      tags.push_back(tag.id);
  return tags;
}

std::optional<GameCharacterVerdict> game_character_baked_tag(const Document& document, const Uuid& owner,
                                                             const ConstraintTag& tag) {
  if (!tag.enabled || core::constraint_kind_is_chain(tag.kind)) return std::nullopt;
  const auto tags = game_character_baked_tags(document, owner);
  if (std::ranges::find(tags, tag.id) == tags.end()) return std::nullopt;
  GameCharacterVerdict verdict;
  verdict.feature = std::string(baked_kind_name(tag.kind));
  if (moved_by_chain(document, owner)) {
    verdict.status = Status::refused;
    verdict.reason = "A chain moves this object, so keys sampled from this tag would fight it. Move the tag to a "
                     "Group above the chain, or exclude it.";
    return verdict;
  }
  using enum ObjectConstraintKind;
  if (tag.kind == track || tag.kind == stabilize || tag.kind == landmark)
    verdict.reason = "Reads footage; sampled into keys in every Action. In a game it no longer follows the footage.";
  else if (tag.kind == attach)
    verdict.reason = "Sampled into keys in every Action. In a game it no longer follows its target.";
  else
    verdict.reason = "Sampled into keys in every Action with the footage or Attach tag on this object, which bake "
                     "together. In a game it no longer reacts.";
  return verdict;
}

bool game_character_baked_tag_track(const Document& document, const core::AnimationTrack& track) {
  const auto tag = core::constraint_tag_of_address(track.property);
  if (!tag) return false;
  const auto tags = game_character_baked_tags(document, track.owner);
  return std::ranges::find(tags, *tag) != tags.end();
}

std::optional<GameCharacterVerdict> game_character_object_row(const Document& document, const Uuid& id) {
  const auto* image = document.raster.find_image(id);
  if (!image) return std::nullopt;
  if (image->video)
    return GameCharacterVerdict{Status::not_in_output, "Video",
                                "Video footage is not part of a game character; it stays in Vecto."};
  if (image->gltf || image->splat)
    return GameCharacterVerdict{Status::not_in_output, "3D content", "3D content is not part of a game character."};
  return std::nullopt;
}

std::string game_character_keyed_owner_problem(const Document& document, const Uuid& owner) {
  const auto kind = document.node_kind(owner);
  if (kind != core::NodeKind::field && kind != core::NodeKind::effector) return {};
  return in_quotes(document.name_of(owner)) + " is a Field keyed in this Action. A game shows the artwork it "
         "changes as images made at rest, so it cannot follow the Field. Remove its keys or exclude the Action.";
}

std::vector<Uuid> game_character_layers(const Document& document, const std::unordered_set<std::string>& subtree) {
  std::vector<Uuid> layers;
  for (const auto& layer : document.animation_layers())
    if (layer.enabled && layer_moves_subtree(document, layer, subtree)) layers.push_back(layer.id);
  return layers;
}

std::vector<Uuid> game_character_retargeted_clips(const Document& document,
                                                  const std::unordered_set<std::string>& subtree) {
  std::vector<Uuid> clips;
  for (const auto& clip : document.animation_clips())
    if (clip.retarget_map && !clip.layer && targets_subtree(clip, subtree)) clips.push_back(clip.id);
  return clips;
}

void plan_game_character_animation_rows(const Document& document, const Uuid& root,
                                        const std::unordered_set<std::string>& subtree,
                                        const std::set<std::string>& excluded, GameCharacterPlan& plan) {
  const auto add = [&](const Uuid& id, const Uuid& locate, std::string name, std::string feature, Status status,
                       std::string reason) {
    GameCharacterRow row;
    row.id = id.text();
    row.source = locate;
    row.name = std::move(name);
    row.feature = std::move(feature);
    row.status = status;
    row.reason = std::move(reason);
    row.excluded = excluded.contains(row.id);
    plan.rows.push_back(std::move(row));
  };
  for (const auto& layer : document.animation_layers()) {
    if (!layer_moves_subtree(document, layer, subtree)) continue;
    const auto* feature = layer.blend == core::AnimationLayerBlend::override ? "Override layer" : "Additive layer";
    if (!layer.enabled)
      add(layer.id, layer.root, layer.name, feature, Status::not_in_output, "This layer is off, so it changes nothing.");
    else
      add(layer.id, layer.root, layer.name, feature, Status::baked,
          "Merged into every Action (Merge Down); game code layers motion with mixer tracks instead.");
  }
  for (const auto& clip : document.animation_clips()) {
    if (clip.layer || !targets_subtree(clip, subtree)) continue;  // a layer's clips merge with the layer
    const auto* source = document.find_animation_source(clip.source);
    const std::string name = source ? source->name : std::string("Clip");
    if (clip.retarget_map) {
      add(clip.id, clip.root, name + " (Retarget Map)", "Retargeted clip", Status::baked,
          "Played through the Retarget Map onto " + in_quotes(document.name_of(root)) +
              " and stored as keys of an Action of this character.");
      continue;
    }
    if (source && source->character && subtree.contains(source->character->text()))
      add(clip.id, clip.root, name + " (clip)", "Clip", Status::not_in_output,  // the Action's row keeps the name
          "Where this clip plays on the timeline (start, Repeat, Blend In and Out) stays in Vecto; a game plays the "
          "Action with its mixer.");
  }
}

}  // namespace vecto::application
