#pragma once

#include "vecto/core/color_animation.hpp"

#include <array>
#include <string>

namespace vecto::core {

enum class ColorAnimationComponent { lightness, chroma, hue, alpha };
inline constexpr std::array kColorAnimationComponents{
    ColorAnimationComponent::lightness, ColorAnimationComponent::chroma,
    ColorAnimationComponent::hue, ColorAnimationComponent::alpha};

[[nodiscard]] constexpr std::string_view color_component_name(ColorAnimationComponent component) noexcept {
  switch (component) {
    case ColorAnimationComponent::lightness: return "lightness";
    case ColorAnimationComponent::chroma: return "chroma";
    case ColorAnimationComponent::hue: return "hue";
    case ColorAnimationComponent::alpha: return "alpha";
  }
  return {};
}

[[nodiscard]] inline std::string color_component_animation_property(
    std::string_view color, ColorAnimationComponent component) {
  return std::string(color) + ".component." + std::string(color_component_name(component));
}

struct ColorComponentAddress final {
  std::string_view color_property;
  ColorAnimationComponent component;
};

[[nodiscard]] inline std::optional<ColorComponentAddress> parse_color_component_property(
    std::string_view property) noexcept {
  constexpr std::string_view separator = ".component.";
  const auto split = property.find(separator);
  if (split == std::string_view::npos || split == 0) return {};
  for (const auto component : kColorAnimationComponents)
    if (property.substr(split + separator.size()) == color_component_name(component))
      return ColorComponentAddress{property.substr(0, split), component};
  return {};
}

[[nodiscard]] inline double& color_component(OklchColor& color, ColorAnimationComponent component) noexcept {
  switch (component) {
    case ColorAnimationComponent::lightness: return color.lightness;
    case ColorAnimationComponent::chroma: return color.chroma;
    case ColorAnimationComponent::hue: return color.hue;
    case ColorAnimationComponent::alpha: return color.alpha;
  }
  return color.alpha;
}

[[nodiscard]] inline double color_component_value(Color color, ColorAnimationComponent component) noexcept {
  auto channels = animation_oklch(color);
  return color_component(channels, component);
}

[[nodiscard]] inline bool valid_color_component_value(ColorAnimationComponent component, double value) noexcept {
  if (!std::isfinite(value)) return false;
  if (component == ColorAnimationComponent::alpha) return value >= 0.0 && value <= 1.0;
  if (component == ColorAnimationComponent::chroma) return value >= 0.0;
  return true;
}

// Alpha-only edits retain RGB and its encoding exactly. Hue keys are unwrapped
// degrees: their scalar curves can author multiple turns without a hue-route flag.
[[nodiscard]] inline Color color_with_component(Color color, ColorAnimationComponent component, double value) noexcept {
  if (component == ColorAnimationComponent::alpha) { color.alpha = value; return color; }
  auto channels = animation_oklch(color);
  color_component(channels, component) = value;
  return color_in_space(animation_rgb(channels), color.space);
}

} // namespace vecto::core
