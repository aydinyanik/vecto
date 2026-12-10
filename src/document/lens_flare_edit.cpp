#include "vecto/core/lens_flare_edit.hpp"
#include "vecto/core/appearance.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
bool owns(const EffectEntry& effect, const Uuid& element) noexcept {
  return std::ranges::find(effect.lens_flare.elements, element, &LensFlareElement::id) !=
      effect.lens_flare.elements.end();
}
} // namespace

const EffectEntry* lens_flare_edit_source(
    std::span<const EffectEntry* const> effects, const EffectProperties& properties) noexcept {
  if (effects.empty()) return nullptr;
  std::optional<Uuid> named;
  if (properties.lens_flare_element) named = properties.lens_flare_element->source_effect;
  for (const auto* source : {properties.lens_flare_elements ? &properties.lens_flare_elements->source_effect : nullptr,
                             properties.lens_flare_group ? &properties.lens_flare_group->source_effect : nullptr}) {
    if (!source) continue;
    if (named && *named != *source) return nullptr;
    named = *source;
  }
  if (!named) return effects.front();
  const auto source = std::ranges::find_if(effects, [&](const auto* effect) { return effect->id == *named; });
  return source == effects.end() ? nullptr : *source;
}

bool apply_lens_flare_element_edit(const EffectEntry& source, const EffectEntry& before,
    EffectEntry& target, const EffectProperties& properties) {
  if (source.type != EffectType::lens_flare || target.type != EffectType::lens_flare) return false;
  const auto& from = source.lens_flare.elements;
  const auto& to = before.lens_flare.elements;
  const auto& from_groups = source.lens_flare.groups;
  const auto& to_groups = before.lens_flare.groups;
  if (properties.lens_flare_elements) {
    const auto& edit = *properties.lens_flare_elements;
    auto elements = edit.elements;
    auto groups = edit.groups ? *edit.groups : from_groups;
    if (source.id != target.id) {
      // Existing source elements and groups become the target's at the same ordinal;
      // new ones get fresh IDs in every other FX.
      if (from.size() != to.size() || from_groups.size() != to_groups.size()) return false;
      std::vector<std::pair<Uuid, Uuid>> mapped_groups;
      for (auto& group : groups) {
        const auto existing = std::ranges::find(from_groups, group.id, &LensFlareGroup::id);
        const auto id = existing != from_groups.end()
            ? to_groups[static_cast<std::size_t>(existing - from_groups.begin())].id : make_uuid_v7();
        mapped_groups.emplace_back(group.id, id);
        if (existing != from_groups.end()) group = to_groups[static_cast<std::size_t>(existing - from_groups.begin())];
        group.id = id;
      }
      for (auto& element : elements) {
        const auto membership = element.group;
        const auto existing = std::ranges::find(from, element.id, &LensFlareElement::id);
        if (existing != from.end()) element = to[static_cast<std::size_t>(existing - from.begin())];
        else element = duplicate_lens_flare_element(element);
        element.group.reset();
        if (membership)
          for (const auto& [source_group, target_group] : mapped_groups)
            if (source_group == *membership) element.group = target_group;
      }
    }
    target.lens_flare.elements = std::move(elements);
    if (edit.groups || source.id != target.id) target.lens_flare.groups = std::move(groups);
  }
  if (properties.lens_flare_group) {
    auto patch = *properties.lens_flare_group;
    const auto group = std::ranges::find(from_groups, patch.group, &LensFlareGroup::id);
    if (patch.source_effect != source.id || group == from_groups.end()) return false;
    if (source.id != target.id) {
      if (from_groups.size() != to_groups.size()) return false;
      patch.source_effect = target.id;
      patch.group = to_groups[static_cast<std::size_t>(group - from_groups.begin())].id;
    }
    if (!apply_lens_flare_group_patch(target.lens_flare, patch)) return false;
  }
  if (properties.lens_flare_element) {
    auto patch = *properties.lens_flare_element;
    if (patch.source_effect != source.id || !owns(source, patch.element)) return false;
    if (source.id != target.id) {
      if (from.size() != to.size()) return false;
      const auto index = static_cast<std::size_t>(
          std::ranges::find(from, patch.element, &LensFlareElement::id) - from.begin());
      patch.source_effect = target.id;
      patch.element = to[index].id;
      // A ramp replacement keeps the target's stop IDs where the stop counts match.
      if (patch.ramp) {
        const auto& source_ramp = from[index].ramp;
        const auto& target_ramp = to[index].ramp;
        for (auto& stop : *patch.ramp) {
          const auto existing = std::ranges::find(source_ramp, stop.id, &GradientStop::id);
          if (existing != source_ramp.end() && source_ramp.size() == target_ramp.size())
            stop.id = target_ramp[static_cast<std::size_t>(existing - source_ramp.begin())].id;
          else
            stop.id = make_uuid_v7();
        }
      }
      // A curve replacement keeps the target's point IDs where the point counts match.
      for (const auto& curve : lens_flare_curves()) {
        auto& points = patch.*curve.patch;
        if (!points) continue;
        const auto& source_points = from[index].*curve.member;
        const auto& target_points = to[index].*curve.member;
        for (auto& point : *points) {
          const auto existing = std::ranges::find(source_points, point.id, &SplineProfilePoint::id);
          if (existing != source_points.end() && source_points.size() == target_points.size())
            point.id = target_points[static_cast<std::size_t>(existing - source_points.begin())].id;
          else
            point.id = make_uuid_v7();
        }
      }
    }
    if (!apply_lens_flare_element_patch(target.lens_flare, patch)) return false;
  }
  return valid_lens_flare(target.lens_flare);
}
} // namespace vecto::core
