#pragma once
// Character Definitions over the automation bridge (retargeting R1; plan sections 8 and
// 10.1): side-effect free describes and suggestions for explicit character roots, and one
// DrawingLayerCommands Define, Set or Remove command per edit. Rig setup, never animated.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/character_suggest.hpp"
#include "vecto/core/character_template.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kCharacterTargets = 64;

struct CharacterView final {
  CharacterDefinition definition;
  std::string problem;               // empty when the definition is valid
  std::vector<double> chain_lengths;  // rest lengths, one per chain
  double size{};                      // the size measure's value
  std::vector<CharacterChainSource> sources;  // suggestions only, one per chain
};

struct CharacterDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<CharacterView> characters;  // the targets that have a definition
  std::vector<std::string> undefined;     // the targets that have none
  std::vector<CharacterTemplate> templates;  // the document's character templates
  AutomationState state;
};

struct CharacterSuggestResult final {
  std::optional<LifecycleRefusal> refusal;
  std::optional<CharacterView> suggestion;
  AutomationState state;
};

// capture_pose (Set from Current Pose), apply_pose (Reset Rig to Retarget Pose) and
// clear_pose (Use Rest Pose) edit the retarget pose (DrawingLayerCommands).
// save_template, rename_template, remove_template and add_template edit the document's
// character templates; only save_template names a character (`owner`).
enum class CharacterEditKind : std::uint8_t {
  define, set, remove, capture_pose, apply_pose, clear_pose,
  save_template, rename_template, remove_template, add_template,
};
struct CharacterEditRequest final {
  CharacterEditKind kind{CharacterEditKind::define};
  std::string owner;
  std::optional<CharacterDefinition> definition;  // define (optional) and set; its owner is `owner`
  // Set keeps the stored retarget pose unless the request gives one.
  bool retarget_pose_given{};
  std::string template_id;  // rename_template, remove_template
  std::string name;         // save_template, rename_template
  std::optional<CharacterTemplate> character_template;  // add_template
  const RigSynonyms* synonyms{};  // save_template's part meanings; the starter list without one
};

struct CharacterEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  std::string template_id;  // save_template and add_template: the stored template's ID
  AutomationState state;
};

}  // namespace vecto::core
