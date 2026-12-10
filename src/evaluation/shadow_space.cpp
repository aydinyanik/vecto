#include "vecto/core/shadow_space.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"

#include <algorithm>

namespace vecto::core {
AffineTransform shadow_offset_basis(ShadowSpace space, AffineTransform owner_to_world) noexcept {
  if (space == ShadowSpace::object) return {};
  owner_to_world.tx = owner_to_world.ty = 0;
  return inverse(owner_to_world).value_or(AffineTransform{0, 0, 0, 0, 0, 0});
}

void bind_shadow_space(DrawItem& item) {
  const auto needs_update = [&](const EvaluatedEffect& effect) {
    return (effect.type == EffectType::drop_shadow || effect.type == EffectType::inner_shadow) &&
        effect.shadow_offset_basis != shadow_offset_basis(effect.shadow_space, item.world_matrix);
  };
  if (!std::ranges::any_of(item.style_program.view(), [&](const auto& style) {
        return std::ranges::any_of(style.effects, needs_update);
      })) return;
  for (auto& style : item.style_program)
    for (auto& effect : style.effects)
      if (needs_update(effect))
        effect.shadow_offset_basis = shadow_offset_basis(effect.shadow_space, item.world_matrix);
}
} // namespace vecto::core
