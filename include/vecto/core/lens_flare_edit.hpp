#pragma once
#include "vecto/core/appearance.hpp"
#include "vecto/core/lens_flare.hpp"
#include <utility>
#include <vector>

namespace vecto::core {
struct EffectEntry;
struct EffectProperties;
// The selected FX whose element IDs an element edit names. Element correspondence
// across a multi-selection is by authored ordinal and requires equal element
// counts; element IDs never migrate to another FX.
[[nodiscard]] const EffectEntry* lens_flare_edit_source(
    std::span<const EffectEntry* const>, const EffectProperties&) noexcept;
// Maps the element patch / group patch / structural list edit of `properties` from
// `source` onto `target` (whose authored entry was `before`) and applies it to
// `target`. Groups correspond by ordinal like elements (equal group counts).
[[nodiscard]] bool apply_lens_flare_element_edit(const EffectEntry& source, const EffectEntry& before,
    EffectEntry& target, const EffectProperties&);
// Copies of an FX get fresh element, group, ramp stop, curve point and occluder slot IDs:
// `renew(Uuid&)` replaces (and records) each ID; memberships follow their group.
template <class Renew>
void renew_lens_flare_ids(EffectEntry& effect, Renew&& renew) {
  if (effect.type != EffectType::lens_flare) return;
  std::vector<std::pair<Uuid, Uuid>> groups;
  for (auto& group : effect.lens_flare.groups) {
    const auto previous = group.id;
    renew(group.id);
    groups.emplace_back(previous, group.id);
  }
  for (auto& element : effect.lens_flare.elements) {
    if (element.group)
      for (const auto& [previous, renewed] : groups)
        if (*element.group == previous) {
          element.group = renewed;
          break;
        }
    renew(element.id);
    for (auto& stop : element.ramp) renew(stop.id);
    for (const auto& curve : lens_flare_curves())
      for (auto& point : element.*curve.member) renew(point.id);
  }
  for (auto& occluder : effect.lens_flare_occluders) renew(occluder.id);
}
} // namespace vecto::core
