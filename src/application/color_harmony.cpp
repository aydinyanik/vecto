#include "vecto/application/color_harmony.hpp"

#include "vecto/application/color_picker.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::application {
namespace {

// (RYB hue, HSV hue) anchors of the painter's wheel: red, orange, yellow, green,
// blue, violet. Both columns increase, so the mapping inverts piecewise.
constexpr std::array<std::array<double, 2>, 7> kRybAnchors{{
    {0, 0}, {60, 30}, {120, 60}, {180, 120}, {240, 240}, {300, 285}, {360, 360}}};

double remap(double hue, std::size_t from, std::size_t to) noexcept {
  hue = core::wrap_color_hue(hue);
  for (std::size_t i = 1; i < kRybAnchors.size(); ++i) {
    const auto& a = kRybAnchors[i - 1];
    const auto& b = kRybAnchors[i];
    if (hue <= b[from]) return a[to] + (hue - a[from]) / (b[from] - a[from]) * (b[to] - a[to]);
  }
  return hue;
}

core::ColorProfile own_profile(core::Color color) noexcept {
  return core::color_space_profile(color.space);
}

}  // namespace

std::string_view color_wheel_name(ColorWheelKind wheel) noexcept {
  switch (wheel) {
    case ColorWheelKind::oklch: return "OKHSV";
    case ColorWheelKind::hsv: return "HSB";
    case ColorWheelKind::ryb: return "RYB";
  }
  return {};
}

std::string_view harmony_rule_name(HarmonyRule rule) noexcept {
  switch (rule) {
    case HarmonyRule::complementary: return "Complementary";
    case HarmonyRule::split_complementary: return "Split Complementary";
    case HarmonyRule::analogous: return "Analogous";
    case HarmonyRule::triadic: return "Triadic";
    case HarmonyRule::square: return "Square";
    case HarmonyRule::rectangle: return "Rectangle";
    case HarmonyRule::monochromatic: return "Monochromatic";
    case HarmonyRule::shades: return "Shades";
    case HarmonyRule::custom: return "Custom";
  }
  return {};
}

bool harmony_rule_has_spread(HarmonyRule rule) noexcept {
  return rule == HarmonyRule::analogous || rule == HarmonyRule::split_complementary ||
      rule == HarmonyRule::rectangle;
}

std::vector<HarmonyMember> harmony_members(HarmonyRule rule, double spread,
                                           const std::vector<HarmonyMember>& custom) {
  spread = std::clamp(spread, 1.0, 89.0);
  switch (rule) {
    case HarmonyRule::complementary: return {{0, 0}, {180, 0}};
    case HarmonyRule::split_complementary: return {{0, 0}, {180 - spread, 0}, {180 + spread, 0}};
    case HarmonyRule::analogous: return {{0, 0}, {-spread, 0}, {spread, 0}, {-2 * spread, 0}, {2 * spread, 0}};
    case HarmonyRule::triadic: return {{0, 0}, {120, 0}, {240, 0}};
    case HarmonyRule::square: return {{0, 0}, {90, 0}, {180, 0}, {270, 0}};
    case HarmonyRule::rectangle: return {{0, 0}, {2 * spread, 0}, {180, 0}, {180 + 2 * spread, 0}};
    case HarmonyRule::monochromatic: return {{0, 0}, {0, -.24}, {0, -.12}, {0, .12}, {0, .24}};
    case HarmonyRule::shades: return {{0, 0}, {0, -.1}, {0, -.2}, {0, -.3}, {0, -.4}};
    case HarmonyRule::custom:
      if (custom.empty()) return {{0, 0}};
      return custom;
  }
  return {{0, 0}};
}

double ryb_hue_from_hsv_hue(double hue) noexcept { return remap(hue, 1, 0); }
double hsv_hue_from_ryb_hue(double hue) noexcept { return remap(hue, 0, 1); }

double color_wheel_hue(core::Color color, ColorWheelKind wheel) noexcept {
  if (wheel == ColorWheelKind::oklch) return core::animation_oklch(color).hue;
  const double hue = color_channels(color, ColorModel::hsv, own_profile(color)).values[0];
  return wheel == ColorWheelKind::ryb ? ryb_hue_from_hsv_hue(hue) : core::wrap_color_hue(hue);
}

core::Color rotate_color_hue(core::Color color, double degrees, ColorWheelKind wheel) noexcept {
  if (degrees == 0) return color;
  if (wheel == ColorWheelKind::oklch) {
    auto oklch = core::animation_oklch(color);
    oklch.hue = core::wrap_color_hue(oklch.hue + degrees);
    const auto profile = own_profile(color);
    return core::color_in_space(core::animation_rgb(oklch), core::profile_color_space(profile, false));
  }
  const auto profile = own_profile(color);
  auto channels = color_channels(color, ColorModel::hsv, profile);
  channels.values[0] = wheel == ColorWheelKind::ryb
      ? hsv_hue_from_ryb_hue(ryb_hue_from_hsv_hue(channels.values[0]) + degrees)
      : core::wrap_color_hue(channels.values[0] + degrees);
  return color_from_channels(channels, ColorModel::hsv, profile);
}

core::Color gamut_map_oklch(core::Color color, core::ColorProfile gamut) noexcept {
  const auto space = core::profile_color_space(gamut, false);
  if (color_gamut_fit(color, gamut) == GamutFit::inside) return core::color_in_space(color, space);
  auto oklch = core::animation_oklch(color);
  oklch.lightness = std::clamp(oklch.lightness, 0.0, 1.0);
  const auto fits = [gamut](const core::OklchColor& c) {
    return color_gamut_fit(core::animation_rgb(c), gamut) == GamutFit::inside;
  };
  double low = 0, high = oklch.chroma;
  for (int step = 0; step < 24; ++step) {
    const double mid = (low + high) / 2;
    auto probe = oklch;
    probe.chroma = mid;
    (fits(probe) ? low : high) = mid;
  }
  oklch.chroma = low;
  auto mapped = core::color_in_space(core::animation_rgb(oklch), space);
  // Remove residual round-off so the result reports inside.
  mapped.red = std::clamp(mapped.red, 0.0, 1.0);
  mapped.green = std::clamp(mapped.green, 0.0, 1.0);
  mapped.blue = std::clamp(mapped.blue, 0.0, 1.0);
  return mapped;
}

HueCusp gamut_cusp(double hue, core::ColorProfile gamut) noexcept {
  const auto chroma_at = [&](double lightness) {
    double low = 0, high = .5;
    for (int step = 0; step < 20; ++step) {
      const double mid = (low + high) / 2;
      (color_gamut_fit(core::animation_rgb({lightness, mid, hue, 1}), gamut) == GamutFit::inside ? low : high) = mid;
    }
    return low;
  };
  // Maximum chroma over lightness is unimodal: golden-section search.
  double a = .05, b = .99;
  constexpr double ratio = .6180339887498949;
  double x1 = b - ratio * (b - a), x2 = a + ratio * (b - a);
  double f1 = chroma_at(x1), f2 = chroma_at(x2);
  for (int step = 0; step < 28; ++step) {
    if (f1 < f2) { a = x1; x1 = x2; f1 = f2; x2 = a + ratio * (b - a); f2 = chroma_at(x2); }
    else { b = x2; x2 = x1; f2 = f1; x1 = b - ratio * (b - a); f1 = chroma_at(x1); }
  }
  const double lightness = (a + b) / 2;
  return {lightness, chroma_at(lightness)};
}

core::Color okhsv_color(double hue, double saturation, double value, double alpha,
                        core::ColorProfile gamut) noexcept {
  const auto cusp = gamut_cusp(hue, gamut);
  saturation = std::clamp(saturation, 0.0, 1.0);
  value = std::clamp(value, 0.0, 1.0);
  // Bilinear over the white-cusp-black triangle; the white-cusp edge can bulge
  // slightly past the gamut, which chroma reduction absorbs invisibly.
  const core::OklchColor oklch{value * (1 - saturation + saturation * cusp.lightness),
                               value * saturation * cusp.chroma, core::wrap_color_hue(hue), 1};
  auto color = gamut_map_oklch(core::animation_rgb(oklch), gamut);
  color.alpha = alpha;
  return color;
}

std::array<double, 2> okhsv_coordinates(core::Color color, core::ColorProfile gamut) noexcept {
  const auto oklch = core::animation_oklch(color);
  const auto cusp = gamut_cusp(oklch.hue, gamut);
  const double chroma = cusp.chroma > 0 ? std::clamp(oklch.chroma / cusp.chroma, 0.0, 1.0) : 0.0;  // = v*s
  const double value = std::clamp(oklch.lightness + chroma * (1 - cusp.lightness), 0.0, 1.0);
  return {value > 1e-9 ? std::clamp(chroma / value, 0.0, 1.0) : 0.0, value};
}

std::vector<core::Color> harmony_colors(core::Color base, const std::vector<HarmonyMember>& members,
                                        ColorWheelKind wheel, core::ColorProfile gamut, HarmonyStyle style) {
  std::vector<core::Color> result;
  result.reserve(members.size());
  const auto space = core::profile_color_space(gamut, false);
  const auto base_oklch = core::animation_oklch(base);
  for (std::size_t i = 0; i < members.size(); ++i) {
    const auto& member = members[i];
    if (member.hue_offset == 0 && member.lightness_offset == 0) {
      // The base stays authored intent, never reinterpreted.
      result.push_back(base);
      continue;
    }
    auto color = core::color_in_space(base, space);
    // Give neutral seeds a chromatic direction before rotating a device wheel.
    // The base chip itself always remains exact.
    if (style == HarmonyStyle::vibrant && base_oklch.chroma < .02)
      color = gamut_map_oklch(core::animation_rgb({.65, .16, base_oklch.hue, base.alpha}), gamut);
    color = rotate_color_hue(color, member.hue_offset, wheel);
    if (style == HarmonyStyle::vibrant) {
      const double hue = wheel == ColorWheelKind::oklch
          ? core::wrap_color_hue(base_oklch.hue + member.hue_offset) : core::animation_oklch(color).hue;
      if (member.lightness_offset != 0) {
        // Monochromatic and shade rules retain their ordered lightness steps.
        color = core::animation_rgb({std::clamp(base_oklch.lightness + member.lightness_offset, .02, .98),
            std::max(.14, base_oklch.chroma), hue, base.alpha});
      } else {
        // Accent / deep / tint / accent. Use the OKHSV white-cusp-black
        // triangle, with perceptual tone ranges so a "deep" yellow really is
        // darker than a bright blue, despite their different gamut cusps.
        const auto cusp = gamut_cusp(hue, gamut);
        const std::array lightness{std::clamp(cusp.lightness + .08, .60, .82),
            std::clamp(cusp.lightness * .68, .30, .46), .86,
            std::clamp(cusp.lightness, .50, .72)};
        const auto tone = (i - 1) % lightness.size();
        const double l = lightness[tone];
        const double triangle = l < cusp.lightness ? l / cusp.lightness : (1 - l) / (1 - cusp.lightness);
        color = core::animation_rgb({l, cusp.chroma * triangle * .94, hue, base.alpha});
      }
    } else if (member.lightness_offset != 0) {
      auto oklch = core::animation_oklch(color);
      oklch.lightness = std::clamp(oklch.lightness + member.lightness_offset, 0.02, 0.98);
      color = core::animation_rgb(oklch);
    }
    color = gamut_map_oklch(color, gamut);
    color.alpha = base.alpha;
    result.push_back(color);
  }
  return result;
}

}  // namespace vecto::application
