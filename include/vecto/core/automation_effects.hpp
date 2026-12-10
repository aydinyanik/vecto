#pragma once
// API-015 Style tags and FX stacks over explicit IDs (docs/slices/API-015-styles-effects.md): the FX
// catalog with each kind's editable parameters (the shared FX field table), a side-effect free describe of
// Style tags and FX stacks, and Style tag / FX stack / FX parameter edits through the desktop's
// StyleCommands and EffectCommands. The caller's object selection never changes.
#include "vecto/core/animation_value.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/effect_types.hpp"
#include "vecto/core/fx_baker.hpp"
#include "vecto/core/material.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {
struct ReactionDiffusionFrozen;
}

namespace vecto::core {
inline constexpr std::size_t kEffectTargets = 16, kEffectDescribedTags = 16, kEffectDescribedEffects = 64,
                             kEffectReferences = 32, kEffectParameterEdits = 48, kEffectCatalogKinds = 16;

enum class EffectParameterType { number, integer, boolean, token, color, reference, text, reference_list };
// The Halftone FX Shape Set: an ordered object ID list (structural, never keyed). The bridge carries it as a
// JSON array; the native value is the IDs joined by commas (empty clears the list).
inline constexpr std::string_view kEffectHalftoneShapesField = "halftone.shapes";
struct EffectParameterInfo final {
  std::string field;
  EffectParameterType type{EffectParameterType::number};
  std::optional<std::pair<double, double>> range;  // bounded numbers only
  std::vector<std::string> choices;                 // mode tokens
  bool animatable{true};                            // false: FX Baker storage settings
};
struct EffectKindInfo final {
  EffectType type{EffectType::unknown};
  bool container{}, addable{};
  std::vector<EffectParameterInfo> parameters;
};
// Every FX kind (not `unknown`) with its parameters: the FX field table's fields that have a patch slot.
[[nodiscard]] const std::vector<EffectKindInfo>& effect_catalog();
// The mode tokens of FX `type`'s parameter `field`; empty when it is not a Mode parameter.
[[nodiscard]] std::span<const std::string> effect_parameter_choices(EffectType type, std::string_view field);

struct EffectParameterValue final {
  std::string field;
  AnimationValue value;
  bool animated{};
};
struct EffectDescription final {
  Uuid id;
  std::size_t index{};
  EffectType type{EffectType::unknown};
  bool enabled{};
  std::optional<Uuid> group;
  std::vector<EffectParameterValue> parameters;
};
struct StyleTagDescription final {
  Uuid id, definition;
  std::string name;
  bool enabled{};
  std::size_t owners{}, entry_count{}, effect_count{};
  std::vector<EffectDescription> effects;  // describe with effects only
};
struct StyleTargetDescription final {
  Uuid id;
  std::vector<StyleTagDescription> tags;  // left to right, at most kEffectDescribedTags
  std::size_t tag_count{};
};
struct StyleDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<StyleTargetDescription> targets;
  bool effects_truncated{};
  AutomationState state;
};

enum class EffectEditKind {
  style_add, style_link, style_copy, style_move, style_unique, style_remove, style_enable,
  add, duplicate, remove, move, enable, set,
  focus_blur_focus_at,            // Depth of Field: the focus pipette at a document point
  focus_blur_aperture_preset,     // Depth of Field: a named aperture artwork preset
  remove_many,                    // Delete several FX in one undo step
  move_to,                        // Move several FX to a Style or object, optionally at an anchor FX
  reaction_diffusion_freeze,      // Live Reaction Diffusion: store the canvas capture (`frozen`)
  reaction_diffusion_unfreeze,    // Live Reaction Diffusion: remove the stored capture
  lenia_freeze,                   // Live Lenia: store the canvas capture (`frozen`)
  lenia_unfreeze,                 // Live Lenia: remove the stored capture
  set_profile                     // One FX curve (falloff, remap, profile, Curves channel): `profile`, `profile_points`
};
struct EffectRef final {
  std::string style, effect;  // style: a Style tag or definition ID
};
struct EffectEditRequest final {
  EffectEditKind kind{EffectEditKind::set};
  std::string target;                              // style_add/link/copy/move, add: object (add: or Style); move_to: both
  std::string anchor;                              // move_to: an FX of the target Style; empty is the end of the stack
  bool after{}, inside{};                          // move_to: relative to the anchor (inside: its FX Group)
  std::string tag;                                 // style_link/copy/move/unique/remove/enable
  EffectRef effect;                                // duplicate/remove/move/enable
  EffectType type{EffectType::unknown};            // add
  std::optional<std::size_t> index;                // optional except style_move and move
  bool enabled{};                                  // style_enable, enable
  // set: an FX branch output picked for one source field (`{field, branch}`; the picker's FX menu or a dropped FX).
  std::optional<std::pair<std::string, FxBranchSource>> branch_source;
  std::vector<EffectRef> effects;                  // set, remove_many, move_to
  std::vector<std::pair<std::string, AnimationValue>> parameters;  // set
  std::vector<GradientStop> ramp;                  // set: replaces the FX color ramp (ids ignored)
  std::optional<std::pair<double, double>> point;  // focus_blur_focus_at: document coordinates
  std::string preset;                              // focus_blur_aperture_preset
  std::string profile;                             // set_profile: the curve name (automation_effect_profiles.hpp)
  std::vector<DeformerRemapPoint> profile_points;  // set_profile: an id is a displayed point, else a new point
  bool replace_values{};                           // set_profile: the curve editor's whole-profile apply
  // reaction_diffusion_freeze, lenia_freeze: the running simulation read back by the desktop canvas.
  std::shared_ptr<const ReactionDiffusionFrozen> frozen;
};
struct EffectEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> created;         // the new tag (style add/link/copy), definition (unique) or FX
  std::vector<Uuid> created_styles;  // add: a Style tag created for the FX
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};

// API-036 FX Baker (docs/slices/API-036-fx-baker.md): explicit Baker items resolved for describe, bake and
// Clear Bake. The bake store, jobs and status are the desktop's (FxBakeJobs); this resolves and validates them.
inline constexpr std::size_t kFxBakers = 16;
struct FxBakerTarget final {
  EffectRef ref;          // as named by the caller
  Uuid definition, effect;
  bool enabled{};
  FxBakerSettings settings;
  std::vector<Uuid> owners;  // every owner of the Baker's Style
};
struct FxBakePlan final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<FxBakerTarget> bakers;
  AutomationState state;
};
}  // namespace vecto::core
