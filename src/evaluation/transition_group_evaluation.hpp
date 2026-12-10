#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include <algorithm>

namespace vecto::core {
// FX and Masks on an ordinary Group process one combined image of its owned
// children. FX Layers also reach preceding (paint-behind) siblings.
inline bool group_has_composite_effects(const Document& document, const Uuid& id) {
  if (!document.masks.masks_of(id).empty()) return true;
  const auto* appearance = document.appearance.appearance_of(id);
  if (!appearance) return false;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (definition && !definition->effects.empty()) return true;
  }
  return false;
}
inline bool generator_has_output_mask(const Document& document, const Uuid& id) {
  if (!document.find_generate_modifier(id) && !document.find_blend(id) && !document.find_boolean(id)) return false;
  if (document.masks.masks_output(id)) return true;
  const auto* appearance = document.appearance.appearance_of(id);
  if (!appearance) return false;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* style = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (style && std::ranges::any_of(style->effects, [](const auto& e) {
      return e.type == EffectType::mask && mask_targets(e.mask.target, MaskTarget::object);
    })) return true;
  }
  return false;
}
} // namespace vecto::core
