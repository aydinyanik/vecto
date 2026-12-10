#include "vecto/core/speed_lines.hpp"
#include <cmath>

namespace vecto::core {
namespace {
#define VECTO_SPEED_LINES_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE, SUFFIX, FIELD, NEUTRAL) \
  SpeedLinesProperty{"speed_lines." #MEMBER, LABEL, LOW, HIGH, DEFAULT, SCALE, SUFFIX, FIELD, NEUTRAL, \
      &SpeedLinesSettings::MEMBER, &SpeedLinesPatch::MEMBER},
constexpr std::array properties{VECTO_SPEED_LINES_PROPERTIES(VECTO_SPEED_LINES_DESCRIPTOR)};
#undef VECTO_SPEED_LINES_DESCRIPTOR
#define VECTO_SPEED_LINES_INT_DESCRIPTOR(MEMBER, DEFAULT, LOW, HIGH, LABEL) \
  SpeedLinesInteger{"speed_lines." #MEMBER, LABEL, LOW, HIGH, DEFAULT, \
      &SpeedLinesSettings::MEMBER, &SpeedLinesPatch::MEMBER},
constexpr std::array integers{VECTO_SPEED_LINES_INTEGERS(VECTO_SPEED_LINES_INT_DESCRIPTOR)};
#undef VECTO_SPEED_LINES_INT_DESCRIPTOR
constexpr std::array colors{
    SpeedLinesColorSlot{"speed_lines.color", "Color", &SpeedLinesSettings::color, &SpeedLinesPatch::color},
    SpeedLinesColorSlot{"speed_lines.paper_color", "Paper", &SpeedLinesSettings::paper_color,
        &SpeedLinesPatch::paper_color},
    SpeedLinesColorSlot{"speed_lines.end_color", "End Color", &SpeedLinesSettings::end_color,
        &SpeedLinesPatch::end_color}};
template <std::size_t N>
std::string_view name(const std::array<std::string_view, N>& names, std::size_t index) noexcept {
  return index < N ? names[index] : std::string_view{};
}
template <class T, std::size_t N>
std::optional<T> parse(const std::array<std::string_view, N>& names, std::string_view value) noexcept {
  for (std::size_t i = 0; i < N; ++i) if (names[i] == value) return static_cast<T>(i);
  return std::nullopt;
}
} // namespace
std::string_view speed_lines_enum_name(SpeedLinesLayout value) noexcept {
  return name(speed_lines_layout_names, std::size_t(value));
}
std::string_view speed_lines_enum_name(SpeedLinesStyle value) noexcept {
  return name(speed_lines_style_names, std::size_t(value));
}
std::string_view speed_lines_enum_name(SpeedLinesPlacement value) noexcept {
  return name(speed_lines_placement_names, std::size_t(value));
}
std::string_view speed_lines_enum_name(SpeedLinesFrame value) noexcept {
  return name(speed_lines_frame_names, std::size_t(value));
}
std::string_view speed_lines_enum_name(SpeedLinesGrowFrom value) noexcept {
  return name(speed_lines_grow_from_names, std::size_t(value));
}
template <> std::optional<SpeedLinesLayout> parse_speed_lines_enum(std::string_view value) noexcept {
  return parse<SpeedLinesLayout>(speed_lines_layout_names, value);
}
template <> std::optional<SpeedLinesStyle> parse_speed_lines_enum(std::string_view value) noexcept {
  return parse<SpeedLinesStyle>(speed_lines_style_names, value);
}
template <> std::optional<SpeedLinesPlacement> parse_speed_lines_enum(std::string_view value) noexcept {
  return parse<SpeedLinesPlacement>(speed_lines_placement_names, value);
}
template <> std::optional<SpeedLinesFrame> parse_speed_lines_enum(std::string_view value) noexcept {
  return parse<SpeedLinesFrame>(speed_lines_frame_names, value);
}
template <> std::optional<SpeedLinesGrowFrom> parse_speed_lines_enum(std::string_view value) noexcept {
  return parse<SpeedLinesGrowFrom>(speed_lines_grow_from_names, value);
}
std::span<const SpeedLinesProperty> speed_lines_properties() noexcept { return properties; }
std::span<const SpeedLinesInteger> speed_lines_integers() noexcept { return integers; }
std::span<const SpeedLinesColorSlot> speed_lines_color_slots() noexcept { return colors; }
const SpeedLinesProperty* find_speed_lines_property(std::string_view id) noexcept {
  for (const auto& property : properties) if (property.id == id) return &property;
  return nullptr;
}
const SpeedLinesInteger* find_speed_lines_integer(std::string_view id) noexcept {
  for (const auto& property : integers) if (property.id == id) return &property;
  return nullptr;
}
bool speed_lines_property_applies(const SpeedLinesSettings& settings, std::string_view property, bool fx) noexcept {
  const bool radial = settings.layout == SpeedLinesLayout::radial;
  const auto style = radial ? settings.style : SpeedLinesStyle::lines;
  if (speed_lines_fx_only(property)) return fx;
  if (property == "speed_lines.style" || property == "speed_lines.edge_jitter") return radial;
  if (property == "speed_lines.band_width" || property == "speed_lines.path_object") return settings.layout == SpeedLinesLayout::path;
  if (property == "speed_lines.angle") return settings.layout != SpeedLinesLayout::path;
  if (property == "speed_lines.fill_start" || property == "speed_lines.streaks")
    return style == SpeedLinesStyle::beta_flash;
  if (property == "speed_lines.outline_width") return style == SpeedLinesStyle::uni_flash;
  if (property == "speed_lines.paper_color") return style != SpeedLinesStyle::lines;
  if (property == "speed_lines.gradient" || property == "speed_lines.end_color" ||
      property == "speed_lines.fade_start" || property == "speed_lines.fade_end")
    return style == SpeedLinesStyle::lines;
  if (property == "speed_lines.boil_amount") return settings.boil_hold > 0;
  return true;
}
bool valid_speed_lines(const SpeedLinesSettings& settings) noexcept {
  if (speed_lines_enum_name(settings.layout).empty() || speed_lines_enum_name(settings.style).empty() ||
      speed_lines_enum_name(settings.placement).empty() || speed_lines_enum_name(settings.frame).empty() ||
      speed_lines_enum_name(settings.grow_from).empty()) return false;
  for (const auto& p : properties) {
    const double value = settings.*p.member;
    if (!std::isfinite(value) || value < p.minimum || value > p.maximum) return false;
  }
  for (const auto& p : integers) {
    const auto value = settings.*p.member;
    if (value < p.minimum || value > p.maximum) return false;
  }
  for (const auto& slot : colors) if (!valid_color(settings.*slot.member)) return false;
  return true;
}
void apply_speed_lines_patch(SpeedLinesSettings& settings, const SpeedLinesPatch& patch) {
  if (patch.layout) settings.layout = *patch.layout;
  if (patch.style) settings.style = *patch.style;
  if (patch.placement) settings.placement = *patch.placement;
  if (patch.frame) settings.frame = *patch.frame;
  if (patch.grow_from) settings.grow_from = *patch.grow_from;
  if (patch.sample_input_color) settings.sample_input_color = *patch.sample_input_color;
  for (const auto& p : properties) if (patch.*p.patch) settings.*p.member = *(patch.*p.patch);
  for (const auto& p : integers) if (patch.*p.patch) settings.*p.member = *(patch.*p.patch);
  for (const auto& slot : colors) if (patch.*slot.patch) settings.*slot.member = *(patch.*slot.patch);
}
SpeedLinesPatch speed_lines_preset(SpeedLinesPreset preset) noexcept {
  SpeedLinesPatch p;
  // Every preset sets the full shape so switching between them is deterministic.
  const auto shape = [&](SpeedLinesLayout layout, SpeedLinesStyle style, std::int32_t count, double length,
                         double length_random, double width, double width_random, double taper_start,
                         double taper_end, double taper_curve) {
    p.layout = layout; p.style = style; p.count = count; p.length = length; p.length_random = length_random;
    p.width = width; p.width_random = width_random; p.taper_start = taper_start; p.taper_end = taper_end;
    p.taper_curve = taper_curve; p.bend = 0.; p.angle = 0.; p.angle_jitter = 0.; p.line_opacity = 1.;
    p.opacity_random = 0.; p.travel = 0.; p.boil_hold = 2; p.boil_amount = 1.; p.edge_jitter = .35;
    p.spacing_random = .7; p.bundling = .35; p.bundle_size = 4;
    // The default light Roughness reads as hand-inked; Impact Burst pushes it further.
    p.softness = 0.; p.roughness = .2; p.roughness_scale = 40.; p.gradient = 0.; p.fade_start = 0.; p.fade_end = 0.;
  };
  switch (preset) {
    case SpeedLinesPreset::focus:
      shape(SpeedLinesLayout::radial, SpeedLinesStyle::lines, 240, 1400., .6, 7., .6, 1., 0., 1.4);
      break;
    case SpeedLinesPreset::impact:
      shape(SpeedLinesLayout::radial, SpeedLinesStyle::lines, 90, 1600., .3, 24., .8, 1., 0., 2.2);
      p.edge_jitter = .9; p.bundling = .6; p.bundle_size = 3; p.roughness = .35; p.roughness_scale = 90.;
      break;
    case SpeedLinesPreset::speed:
      shape(SpeedLinesLayout::parallel, SpeedLinesStyle::lines, 160, 900., .7, 3., .7, .5, .5, 1.6);
      p.bundling = .5;
      break;
    case SpeedLinesPreset::streak:
      shape(SpeedLinesLayout::parallel, SpeedLinesStyle::lines, 60, 1200., .5, 16., .6, .5, .5, .7);
      p.line_opacity = .55; p.opacity_random = .6; p.bundling = .2; p.boil_hold = 0; p.travel = 2400.;
      p.softness = 8.; p.fade_start = .25; p.fade_end = .45;
      break;
    case SpeedLinesPreset::beta_flash:
      shape(SpeedLinesLayout::radial, SpeedLinesStyle::beta_flash, 160, 560., .6, 26., .4, 0., 1., .9);
      p.edge_jitter = .15; p.fill_start = 0.; p.streaks = .6;
      break;
    case SpeedLinesPreset::uni_flash:
      shape(SpeedLinesLayout::radial, SpeedLinesStyle::uni_flash, 320, 300., .55, 10., .5, .55, .45, 1.2);
      p.edge_jitter = .2; p.outline_width = 2.5; p.bundling = .2;
      break;
    case SpeedLinesPreset::vortex:
      shape(SpeedLinesLayout::radial, SpeedLinesStyle::lines, 200, 1400., .5, 8., .5, 1., 0., 1.2);
      p.bend = 70.;
      break;
  }
  return p;
}
} // namespace vecto::core
