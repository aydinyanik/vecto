#include "vecto/core/lens_flare_presets.hpp"

#include <algorithm>
#include <utility>

// Preset values, capture, apply and matching (LF-3). The file format lives in
// lens_flare_preset_codec.cpp, the built-in library in lens_flare_preset_library.cpp.
namespace vecto::core {
namespace {
// The Light Source and Lens Center values (and Strength): the shot's, never a preset's.
// The population lights' values (LF-4a) and the Bright Spots detection (LF-4b) belong
// to the shot as well.
constexpr std::array<std::string_view, 20> kShotValues{
    "strength", "position_x", "position_y", "offset_x", "offset_y", "source_size", "center_offset_x",
    "center_offset_y", "max_lights", "center_falloff", "vary_intensity", "vary_rotation", "vary_spacing",
    "variation_seed", "spot_threshold", "spot_spacing", "spot_size_by_area", "spot_stability",
    "spot_color_from_image", "spot_intensity_from_brightness"};

std::string_view member_name(std::string_view property) noexcept {
  constexpr std::string_view prefix = "lens_flare.";
  return property.starts_with(prefix) ? property.substr(prefix.size()) : property;
}

// Element and group lists with every ID cleared and memberships as group ordinals,
// so two lists compare by their values.
struct Normalized final {
  std::vector<LensFlareElement> elements;
  std::vector<int> membership;
  std::vector<LensFlareGroup> groups;
  friend bool operator==(const Normalized&, const Normalized&) = default;
};

Normalized normalized(const std::vector<LensFlareElement>& elements, const std::vector<LensFlareGroup>& groups) {
  Normalized result;
  for (auto group : groups) {
    group.id = {};
    result.groups.push_back(std::move(group));
  }
  for (auto element : elements) {
    int ordinal = -1;
    if (element.group)
      for (std::size_t i = 0; i < groups.size(); ++i)
        if (groups[i].id == *element.group) ordinal = int(i);
    result.membership.push_back(ordinal);
    element.id = {};
    element.group.reset();
    for (auto& stop : element.ramp) stop.id = {};
    for (const auto& curve : lens_flare_curves())
      for (auto& point : element.*curve.member) point.id = {};
    result.elements.push_back(std::move(element));
  }
  return result;
}

bool bounded_text(const std::string& value, std::size_t limit) noexcept {
  return !value.empty() && value.size() <= limit;
}
} // namespace

bool lens_flare_preset_owns(std::string_view property) noexcept {
  const auto member = member_name(property);
  // The Lens Surface's source and library texture (LF-5) belong to the look; a document
  // image is the shot's (lens_flare_preset_look_for keeps an Image source).
  if (member == "flicker_style" || member == "dirt_source" || member == "dirt_surface" ||
      member == "surface_seed" || member == "surface_scale") return true;
  if (std::ranges::find(kShotValues, member) != kShotValues.end()) return false;
  return std::ranges::any_of(lens_flare_properties(), [&](const LensFlareProperty& p) {
    return member_name(p.id) == member;
  });
}

LensFlarePatch lens_flare_preset_look(const LensFlarePresetValues& values) {
  const LensFlareSettings defaults;
  LensFlarePatch look;
  for (const auto& p : lens_flare_properties()) {
    if (!lens_flare_preset_owns(p.id)) continue;
    look.*p.patch = (values.look.*p.patch).value_or(defaults.*p.member);
  }
  look.flicker_style = values.look.flicker_style.value_or(defaults.flicker_style);
  look.dirt_source = values.look.dirt_source.value_or(defaults.dirt_source);
  look.dirt_surface = values.look.dirt_surface.value_or(defaults.dirt_surface);
  look.surface_seed = values.look.surface_seed.value_or(defaults.surface_seed);
  look.surface_scale = values.look.surface_scale.value_or(defaults.surface_scale);
  return look;
}

LensFlarePatch lens_flare_preset_look_for(const LensFlareSettings& current, const LensFlarePresetValues& values) {
  auto look = lens_flare_preset_look(values);
  if (current.dirt_source == LensFlareDirtSource::image) look.dirt_source.reset();
  return look;
}

LensFlarePresetValues capture_lens_flare_preset(const LensFlareSettings& settings) {
  LensFlarePresetValues values;
  for (const auto& p : lens_flare_properties())
    if (lens_flare_preset_owns(p.id)) values.look.*p.patch = settings.*p.member;
  values.look.flicker_style = settings.flicker_style;
  // A document image never travels with a preset: its look keeps the generator values.
  values.look.dirt_source =
      settings.dirt_source == LensFlareDirtSource::image ? LensFlareDirtSource::generated : settings.dirt_source;
  values.look.dirt_surface = settings.dirt_surface;
  values.look.surface_seed = settings.surface_seed;
  values.look.surface_scale = settings.surface_scale;
  values.elements = settings.elements;
  for (auto& element : values.elements) element.image.reset();
  values.groups = settings.groups;
  return renew_lens_flare_preset(values);
}

LensFlarePresetValues renew_lens_flare_preset(const LensFlarePresetValues& values) {
  auto result = values;
  std::vector<std::pair<Uuid, Uuid>> renewed;
  for (auto& group : result.groups) {
    const auto previous = group.id;
    group.id = make_uuid_v7();
    renewed.emplace_back(previous, group.id);
  }
  for (auto& element : result.elements) {
    element.id = make_uuid_v7();
    if (element.group) {
      const auto found = std::ranges::find(renewed, *element.group, &std::pair<Uuid, Uuid>::first);
      if (found == renewed.end()) element.group.reset();
      else element.group = found->second;
    }
    for (auto& stop : element.ramp) stop.id = make_uuid_v7();
    for (const auto& curve : lens_flare_curves())
      for (auto& point : element.*curve.member) point.id = make_uuid_v7();
  }
  return result;
}

std::optional<LensFlareSettings> apply_lens_flare_preset(LensFlareSettings settings, const LensFlarePresetValues& values,
                                                         LensFlarePresetMode mode) {
  if (mode == LensFlarePresetMode::merge) {
    if (settings.elements.size() + values.elements.size() > kLensFlareMaxElements ||
        settings.groups.size() + values.groups.size() > kLensFlareMaxGroups)
      return std::nullopt;
    settings.elements.insert(settings.elements.end(), values.elements.begin(), values.elements.end());
    settings.groups.insert(settings.groups.end(), values.groups.begin(), values.groups.end());
    return settings;
  }
  if (mode == LensFlarePresetMode::replace) {
    // A new FX's Light Source and Lens Center.
    const LensFlareSettings fresh;
    for (const auto& p : lens_flare_properties())
      if (member_name(p.id) != "strength" && !lens_flare_preset_owns(p.id)) settings.*p.member = fresh.*p.member;
    settings.source_mode = fresh.source_mode;
    settings.light_color = fresh.light_color;
    settings.use_member_color = fresh.use_member_color;
    settings.use_member_opacity = fresh.use_member_opacity;
    settings.use_member_size = fresh.use_member_size;
    settings.normalize = fresh.normalize;
  }
  apply_lens_flare_patch(settings, lens_flare_preset_look_for(settings, values));
  settings.elements = values.elements;
  settings.groups = values.groups;
  return settings;
}

bool lens_flare_shows_preset(const LensFlareSettings& settings, const LensFlarePresetValues& values) {
  const auto look = lens_flare_preset_look(values);
  for (const auto& p : lens_flare_properties())
    if (look.*p.patch && settings.*p.member != *(look.*p.patch)) return false;
  if (settings.flicker_style != *look.flicker_style) return false;
  if (settings.dirt_source != LensFlareDirtSource::image &&
      (settings.dirt_source != *look.dirt_source || settings.dirt_surface != *look.dirt_surface ||
       settings.surface_seed != *look.surface_seed || settings.surface_scale != *look.surface_scale))
    return false;
  return normalized(settings.elements, settings.groups) == normalized(values.elements, values.groups);
}

bool valid_lens_flare_preset(const LensFlarePreset& preset) {
  if (!bounded_text(preset.name, kLensFlarePresetNameLength) ||
      !bounded_text(preset.category, kLensFlarePresetNameLength) || preset.tags.size() > kLensFlareMaxPresetTags ||
      std::ranges::any_of(preset.tags, [](const std::string& tag) {
        return !bounded_text(tag, kLensFlarePresetTagLength);
      }))
    return false;
  const auto& values = preset.values;
  if (values.elements.empty()) return false;
  // Only owned look values; the shot's values are never part of a preset.
  for (const auto& p : lens_flare_properties())
    if (values.look.*p.patch && !lens_flare_preset_owns(p.id)) return false;
  if (values.look.source_mode || values.look.show || values.look.dirt_source == LensFlareDirtSource::image ||
      values.look.light_color ||
      values.look.quality || values.look.use_member_color || values.look.use_member_opacity ||
      values.look.use_member_size || values.look.normalize)
    return false;
  // Values out of range or a broken element list make an invalid FX.
  const auto applied = apply_lens_flare_preset(LensFlareSettings{}, values, LensFlarePresetMode::keep);
  return applied && valid_lens_flare(*applied);
}

const LensFlarePreset* find_builtin_lens_flare_preset(std::string_view id) {
  const auto& presets = builtin_lens_flare_presets();
  const auto found = std::ranges::find(presets, id, &LensFlarePreset::id);
  return found == presets.end() ? nullptr : &*found;
}
} // namespace vecto::core
