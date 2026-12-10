#include "mask_object_evaluation.hpp"

#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/mask_object.hpp"

#include <algorithm>

namespace vecto::core {
namespace {

// The mask category of `component` among `owner`'s appearance; none when it is gone.
std::optional<MaskTarget> component_category(const Document& document, const Uuid& owner, const Uuid& component) {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  const auto entry_category = [](const AppearanceEntry& entry) {
    return entry.kind == AppearanceEntryKind::fill ? MaskTarget::fill : MaskTarget::stroke;
  };
  if (const auto base = std::ranges::find(appearance->base_entries, component, &AppearanceEntry::id);
      base != appearance->base_entries.end()) return entry_category(*base);
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    if (const auto entry = std::ranges::find(definition->entries, component, &AppearanceEntry::id);
        entry != definition->entries.end()) return entry_category(*entry);
    if (const auto effect = std::ranges::find(definition->effects, component, &EffectEntry::id);
        effect != definition->effects.end()) {
      if (effect->type == EffectType::mask) return std::nullopt;
      return effect->type == EffectType::group || effect->type == EffectType::fx_graph ? MaskTarget::group : MaskTarget::effect;
    }
  }
  return std::nullopt;
}

}  // namespace

// One Mask's binding program: on `owner`, or, for a root Mask (no owner), on everything
// behind it. A Mask on an FX Layer limits where the layer's FX show (its contribution).
void append_mask_object_program(const Document& document, const std::optional<Uuid>& owner,
                                const MaskObjectIntent& mask, std::vector<EvaluatedStyleProgram>& styles,
                                std::optional<EvaluationWarning>* warning) {
  const auto& shared = mask_settings_owner(document, mask);
  EvaluatedEffect binding;
  binding.type = EffectType::mask;
  binding.effect = binding.tag = binding.definition = mask.id;
  binding.enabled = mask.enabled && mask.visibility != Visibility::off;
  binding.mask = effective_mask_settings(document, mask);
  binding.mask_source = shared.source;
  binding.mask_mattes = shared.mattes;
  binding.mask.target = MaskTarget::object;
  binding.mask.placement = MaskPlacement::output;
  if (owner && mask.component) {
    const auto category = component_category(document, *owner, *mask.component);
    // A deleted component leaves the Mask dormant instead of masking the owner.
    if (!category) binding.enabled = false;
    else { binding.mask.target = *category; binding.mask_target = mask.component; }
    // A Mask on an FX or FX Group limits where it contributes; the artwork stays.
    if (category == MaskTarget::effect || category == MaskTarget::group)
      binding.mask.placement = MaskPlacement::contribution;
  } else if (const auto* group = owner ? document.find_group(*owner) : nullptr; group && group->filter_layer) {
    // On an FX Layer the Mask is the opacity of the layer's FX: what lies behind stays.
    binding.mask.placement = MaskPlacement::contribution;
  }
  binding.mask_offset = mask_follow_offset(document, mask);
  EvaluatedStyleProgram program{mask.id, mask.id};
  program.effects.push_back(std::move(binding));
  // Mask FX: the settings Mask's Style effects process this binding's coverage.
  for (auto& style : resolve_style_effects(document, shared.id, warning)) {
    if (program.definition == mask.id) program.definition = style.definition;
    for (auto& effect : style.effects) {
      if (!mask_processing_effect(effect.type)) continue;
      if (!effect.group) effect.group = mask.id;
      program.effects.push_back(std::move(effect));
    }
  }
  styles.push_back(std::move(program));
}

void append_mask_object_programs(const Document& document, const Uuid& owner,
                                 std::vector<EvaluatedStyleProgram>& styles,
                                 std::optional<EvaluationWarning>* warning) {
  if (document.masks.all().empty()) return;
  for (const auto* mask : document.masks.masks_of(owner))
    append_mask_object_program(document, owner, *mask, styles, warning);
}

}  // namespace vecto::core
