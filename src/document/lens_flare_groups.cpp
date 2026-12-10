#include "vecto/core/lens_flare.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_LENS_FLARE_GROUP_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX) \
  LensFlareGroupProperty{#MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, &LensFlareGroup::MEMBER, \
                         &LensFlareGroupPatch::MEMBER},
const std::array group_properties{VECTO_LENS_FLARE_GROUP_PROPERTIES(VECTO_LENS_FLARE_GROUP_DESCRIPTOR)};
#undef VECTO_LENS_FLARE_GROUP_DESCRIPTOR

bool finite_tint(const Color& color) noexcept {
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
      std::isfinite(color.alpha);
}
} // namespace

std::span<const LensFlareGroupProperty> lens_flare_group_properties() noexcept { return group_properties; }

std::string lens_flare_group_field(const Uuid& group, std::string_view field) {
  return std::string(kLensFlareGroupPrefix) + group.text() + "." + std::string(field);
}

std::optional<LensFlareGroupAddress> parse_lens_flare_group_field(std::string_view field) {
  if (!field.starts_with(kLensFlareGroupPrefix)) return std::nullopt;
  field.remove_prefix(kLensFlareGroupPrefix.size());
  const auto dot = field.find('.');
  if (dot == std::string_view::npos || !is_uuid_v7(field.substr(0, dot))) return std::nullopt;
  const auto name = field.substr(dot + 1);
  const bool known = name == "enabled" || name == "tint" ||
      std::ranges::any_of(group_properties, [&](const LensFlareGroupProperty& p) { return p.field == name; });
  if (!known) return std::nullopt;
  return LensFlareGroupAddress{Uuid{std::string(field.substr(0, dot))}, name};
}

bool is_lens_flare_component_field(std::string_view field) noexcept {
  return field.starts_with(kLensFlareElementPrefix) || field.starts_with(kLensFlareGroupPrefix);
}

bool valid_lens_flare_group(const LensFlareGroup& group) noexcept {
  if (!is_uuid_v7(group.id.text()) || group.name.size() > kLensFlareMaxNameLength || !finite_tint(group.tint) ||
      group.tint.red < 0 || group.tint.green < 0 || group.tint.blue < 0)
    return false;
  return std::ranges::all_of(group_properties, [&](const LensFlareGroupProperty& property) {
    const double value = group.*property.member;
    return std::isfinite(value) && value >= property.minimum && value <= property.maximum;
  });
}

LensFlareGroup make_lens_flare_group(std::string name) {
  LensFlareGroup group;
  group.id = make_uuid_v7();
  group.name = std::move(name);
  if (group.name.size() > kLensFlareMaxNameLength) group.name.resize(kLensFlareMaxNameLength);
  return group;
}

const LensFlareGroup* find_lens_flare_group(const LensFlareSettings& settings, const Uuid& group) noexcept {
  const auto found = std::ranges::find(settings.groups, group, &LensFlareGroup::id);
  return found == settings.groups.end() ? nullptr : &*found;
}

bool apply_lens_flare_group_patch(LensFlareSettings& settings, const LensFlareGroupPatch& patch) {
  const auto found = std::ranges::find(settings.groups, patch.group, &LensFlareGroup::id);
  if (found == settings.groups.end()) return false;
  auto group = *found;
  if (patch.name) group.name = *patch.name;
  if (patch.enabled) group.enabled = *patch.enabled;
  for (const auto& property : group_properties)
    if (const auto& value = patch.*property.patch) group.*property.member = *value;
  if (patch.tint) group.tint = *patch.tint;
  if (!valid_lens_flare_group(group)) return false;
  *found = std::move(group);
  return true;
}

std::optional<Uuid> group_lens_flare_elements(LensFlareSettings& settings, std::span<const Uuid> elements,
                                              std::string name) {
  if (elements.empty() || settings.groups.size() >= kLensFlareMaxGroups) return std::nullopt;
  const auto named = [&](const LensFlareElement& element) {
    return std::ranges::find(elements, element.id) != elements.end();
  };
  if (std::ranges::any_of(elements, [&](const Uuid& id) {
        return std::ranges::find(settings.elements, id, &LensFlareElement::id) == settings.elements.end();
      }))
    return std::nullopt;
  auto group = make_lens_flare_group(std::move(name));
  const auto id = group.id;
  // Members move together to the first one's place, keeping their list order.
  std::vector<LensFlareElement> members, ordered;
  std::optional<std::size_t> place;
  for (const auto& element : settings.elements) {
    if (!named(element)) {
      ordered.push_back(element);
      continue;
    }
    if (!place) place = ordered.size();
    members.push_back(element);
    members.back().group = id;
  }
  ordered.insert(ordered.begin() + std::ptrdiff_t(*place), members.begin(), members.end());
  // The new group lists before the groups whose first member follows it.
  std::size_t group_place = 0;
  for (std::size_t i = 0; i < *place; ++i) {
    const auto& member = ordered[i].group;
    if (!member) continue;
    const auto at = std::ranges::find(settings.groups, *member, &LensFlareGroup::id);
    if (at != settings.groups.end()) group_place = std::max(group_place, std::size_t(at - settings.groups.begin()) + 1);
  }
  // Groups left empty by the move stay (they list after every element).
  settings.elements = std::move(ordered);
  settings.groups.insert(settings.groups.begin() + std::ptrdiff_t(group_place), std::move(group));
  return id;
}

bool ungroup_lens_flare(LensFlareSettings& settings, const Uuid& group) {
  const auto found = std::ranges::find(settings.groups, group, &LensFlareGroup::id);
  if (found == settings.groups.end()) return false;
  for (auto& element : settings.elements)
    if (element.group == group) element.group.reset();
  settings.groups.erase(found);
  return true;
}
} // namespace vecto::core
