#pragma once

#include "vecto/core/color.hpp"
#include <numbers>

namespace vecto::core {

enum class ColorHueRoute : std::uint8_t { shortest, increasing, decreasing, longest };
[[nodiscard]] inline std::string_view color_hue_route_name(ColorHueRoute route) noexcept {
  switch (route) {
    case ColorHueRoute::shortest: return "shortest";
    case ColorHueRoute::increasing: return "increasing";
    case ColorHueRoute::decreasing: return "decreasing";
    case ColorHueRoute::longest: return "longest";
  }
  return {};
}
[[nodiscard]] inline std::optional<ColorHueRoute> parse_color_hue_route(std::string_view name) noexcept {
  for (auto route : {ColorHueRoute::shortest, ColorHueRoute::increasing,
                     ColorHueRoute::decreasing, ColorHueRoute::longest})
    if (color_hue_route_name(route) == name) return route;
  return {};
}
struct OklchColor final { double lightness{}, chroma{}, hue{}, alpha{1.0}; };

[[nodiscard]] inline double wrap_color_hue(double hue) noexcept {
  hue = std::fmod(hue, 360.0);
  return hue < 0 ? hue + 360.0 : hue;
}

// Extended linear RGB is intentional: do not clamp/quantize animation to SDR.
[[nodiscard]] inline OklchColor animation_oklch(Color color) noexcept {
  const auto c = color_in_space(color, ColorSpace::linear_srgb);
  const double l = std::cbrt(.4122214708*c.red + .5363325363*c.green + .0514459929*c.blue);
  const double m = std::cbrt(.2119034982*c.red + .6806995451*c.green + .1073969566*c.blue);
  const double s = std::cbrt(.0883024619*c.red + .2817188376*c.green + .6299787005*c.blue);
  const double a = 1.9779984951*l - 2.4285922050*m + .4505937099*s;
  const double b = .0259040371*l + .7827717662*m - .8086757660*s;
  return {.2104542553*l + .7936177850*m - .0040720468*s, std::hypot(a,b),
          wrap_color_hue(std::atan2(b,a)*180.0/std::numbers::pi), c.alpha};
}

[[nodiscard]] inline Color animation_rgb(OklchColor c) noexcept {
  const double radians = c.hue*std::numbers::pi/180.0;
  const double a = c.chroma*std::cos(radians), b = c.chroma*std::sin(radians);
  const auto cube = [](double v) { return v*v*v; };
  const double l = cube(c.lightness + .3963377774*a + .2158037573*b);
  const double m = cube(c.lightness - .1055613458*a - .0638541728*b);
  const double s = cube(c.lightness - .0894841775*a - 1.2914855480*b);
  return {4.0767416621*l - 3.3077115913*m + .2309699292*s,
          -1.2684380046*l + 2.6097574011*m - .3413193965*s,
          -.0041960863*l - .7034186147*m + 1.7076147010*s,
          c.alpha, ColorSpace::linear_srgb};
}

[[nodiscard]] inline double color_hue_delta(double from, double to, ColorHueRoute route) noexcept {
  double delta = wrap_color_hue(to - from);
  if (route == ColorHueRoute::increasing) return delta;
  if (route == ColorHueRoute::decreasing) return delta == 0 ? 0 : delta - 360;
  if (delta > 180) delta -= 360; // Exact 180-degree ties take increasing hue.
  if (route == ColorHueRoute::longest) return delta > 0 ? delta - 360 : delta + 360;
  return delta;
}

[[nodiscard]] inline Color interpolate_oklch_color(
    Color from, Color to, double t, ColorHueRoute route = ColorHueRoute::shortest) noexcept {
  if (t <= 0) return from;
  if (t >= 1) return to;
  auto a = animation_oklch(from), b = animation_oklch(to);
  constexpr double neutral = 1e-6;
  const bool gray_a = a.chroma < neutral, gray_b = b.chroma < neutral;
  if (gray_a) a.hue = b.hue;
  if (gray_b) b.hue = a.hue;
  const double delta = gray_a || gray_b ? 0 : color_hue_delta(a.hue, b.hue, route);
  return animation_rgb({std::lerp(a.lightness,b.lightness,t), std::lerp(a.chroma,b.chroma,t),
                        a.hue + delta*t, std::lerp(from.alpha,to.alpha,t)});
}

[[nodiscard]] inline Color interpolate_animation_color(
    Color from, Color to, double t, ColorHueRoute route = ColorHueRoute::shortest) noexcept {
  if (t <= 0) return from;
  if (t >= 1) return to;
  // Two keys of one named ink interpolate its tint; the ink is never re-derived.
  if (color_space_ink(from.space) && color_space_ink(to.space) && from.ink == to.ink)
    return ink_color(from.ink, std::lerp(from.red, to.red, t), std::lerp(from.alpha, to.alpha, t));
  // Two CMYK keys preserve pure K and rich-black recipes between keys.
  if (color_space_cmyk(from.space) && color_space_cmyk(to.space))
    return cmyk_color(std::lerp(from.red, to.red, t), std::lerp(from.green, to.green, t),
                      std::lerp(from.blue, to.blue, t), std::lerp(from.black, to.black, t),
                      std::lerp(from.alpha, to.alpha, t));
  return interpolate_oklch_color(from, to, t, route);
}

} // namespace vecto::core
