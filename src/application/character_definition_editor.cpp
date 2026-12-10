// Character Definition commands (DrawingLayerCommands; vecto/core/character_definition.hpp).
#include "vecto/core/drawing_layer_commands.hpp"

#include "rig_pose_capture.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/rig_poses.hpp"

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

// The rig's own values at the current frame: keyed, without graph writes or poses.
Document keyed_at_current_frame(const EditorCore& editor) {
  auto shown = editor.session_.document;
  apply_animation_samples(shown, sample_animation_frame(editor.session_.document, editor.timeline_.current_frame),
                          shown.mutation_revision() + 1, {});
  return shown;
}

// What the canvas shows: the adopted frame's sampled values (keys and Poses tags) with
// each solved IK chain's Bone rotations and stretch on top (RigChainResult).
Document displayed_pose(const EditorCore& editor) {
  const auto& frame = editor.evaluation_.frame();
  const auto& document = editor.session_.document;
  auto shown = frame.sampled && frame.sampled->id() == document.id() ? *frame.sampled : document;
  const auto turn = [&](const Uuid& bone, double rotation) {
    if (auto* transform = shown.mutable_transform(bone)) {
      transform->rotation = rotation;
      transform->affine.reset();
    }
  };
  for (const auto& chain : frame.rig_chains) {
    if (!chain.problem.empty() || chain.rotations.size() != chain.bones.size() ||
        chain.stretches.size() != chain.bones.size() || chain.follower_rotations.size() != chain.followers.size())
      continue;
    for (std::size_t i = 0; i < chain.bones.size(); ++i) {
      turn(chain.bones[i], chain.rotations[i]);
      if (auto* bone = mutable_bone_of(shown, chain.bones[i])) bone->stretch *= chain.stretches[i];
    }
    for (std::size_t i = 0; i < chain.followers.size(); ++i) turn(chain.followers[i], chain.follower_rotations[i]);
  }
  return shown;
}
}  // namespace

ActionResult DrawingLayerCommands::define_character(const Uuid& owner, std::optional<CharacterDefinition> initial) {
  if (editor_.session_.transaction) return failure("Finish the active edit before defining a character");
  const auto& doc = editor_.session_.document;
  if (!doc.contains_node(owner)) return failure("Choose the character's root object");
  if (doc.characters.find(owner)) return failure("This object already has a Character Definition");
  if (doc.characters.containing(owner)) return failure("This object is already a part of a defined character");
  auto definition = initial ? std::move(*initial) : CharacterDefinition{};
  definition.owner = owner;
  if (auto problem = character_definition_problem(doc, definition); !problem.empty()) return failure(std::move(problem));
  auto candidate = doc;
  if (!candidate.characters.set(std::move(definition))) return failure("The Character Definition is invalid");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Define Character", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::set_character_definition(CharacterDefinition definition, const std::string& label) {
  if (editor_.session_.transaction) return failure("Finish the active edit before editing the character");
  const auto& doc = editor_.session_.document;
  const auto* current = doc.characters.find(definition.owner);
  if (!current) return failure("This object has no Character Definition");
  if (*current == definition) return {true, {}};
  if (auto problem = character_definition_problem(doc, definition); !problem.empty()) return failure(std::move(problem));
  auto candidate = doc;
  if (!candidate.characters.set(std::move(definition))) return failure("The Character Definition is invalid");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history(label.empty() ? std::string("Edit Character") : label, before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::remove_character_definition(const Uuid& owner) {
  if (editor_.session_.transaction) return failure("Finish the active edit before removing the definition");
  const auto& doc = editor_.session_.document;
  if (!doc.characters.find(owner)) return failure("This object has no Character Definition");
  auto candidate = doc;
  (void)candidate.characters.remove(owner);
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Remove Character Definition", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::capture_retarget_pose(const Uuid& owner) {
  if (editor_.session_.transaction) return failure("Finish the active edit before setting the retarget pose");
  const auto& doc = editor_.session_.document;
  const auto* current = doc.characters.find(owner);
  if (!current) return failure("This object has no Character Definition");
  auto definition = *current;
  // What the canvas shows, IK included.
  definition.retarget_pose = character_pose_from(doc, displayed_pose(editor_), owner);
  if (definition.retarget_pose.size() > kMaximumCharacterPoseValues)
    return failure("This character has too many parts for a retarget pose");
  if (definition == *current)
    return failure(current->retarget_pose.empty() ? "The rig is at rest: pose it first, then Set from Current Pose"
                                                  : "The retarget pose already holds this pose");
  return set_character_definition(std::move(definition), "Set Retarget Pose");
}

ActionResult DrawingLayerCommands::apply_retarget_pose(const Uuid& owner) {
  if (editor_.session_.transaction) return failure("Finish the active edit before resetting the rig");
  const auto& doc = editor_.session_.document;
  const auto* current = doc.characters.find(owner);
  if (!current) return failure("This object has no Character Definition");
  const auto shown = keyed_at_current_frame(editor_);
  std::vector<RigPoseValue> writes;
  for (const auto& value : character_retarget_values(doc, *current)) {
    const auto now = animation_base_value(shown, value.part, value.property);
    const AnimationValue target{value.value};
    if (now && rig_pose_value_differs(*now, target)) writes.push_back({value.part, value.property, target});
  }
  if (writes.empty()) return failure("The rig is already in its retarget pose");
  const auto before = editor_.snapshot();
  if (auto result = write_rig_values(editor_, writes); !result.ok) {
    editor_.restore(before);
    editor_.evaluate();
    return result;
  }
  editor_.push_history("Reset Rig to Retarget Pose", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::clear_retarget_pose(const Uuid& owner) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing the retarget pose");
  const auto* current = editor_.session_.document.characters.find(owner);
  if (!current) return failure("This object has no Character Definition");
  if (current->retarget_pose.empty()) return failure("The retarget pose is already the rest pose");
  auto definition = *current;
  definition.retarget_pose.clear();
  return set_character_definition(std::move(definition), "Use Rest Pose as Retarget Pose");
}

}  // namespace vecto::core
