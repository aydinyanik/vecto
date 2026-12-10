#pragma once
#include <initializer_list>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class ShadowSpace { object, canvas };
constexpr std::string_view shadow_space_name(ShadowSpace space) noexcept {
  switch (space) {
    case ShadowSpace::object: return "object";
    case ShadowSpace::canvas: return "canvas";
  }
  return {};
}
constexpr std::optional<ShadowSpace> parse_shadow_space(std::string_view name) noexcept {
  for (auto space : {ShadowSpace::object, ShadowSpace::canvas})
    if (shadow_space_name(space) == name) return space;
  return {};
}

enum class LightColorMode { source, tint, solid, ramp };
constexpr std::string_view light_color_mode_name(LightColorMode mode) noexcept {
  switch (mode) {
    case LightColorMode::source: return "source";
    case LightColorMode::tint: return "tint";
    case LightColorMode::solid: return "solid";
    case LightColorMode::ramp: return "ramp";
  }
  return {};
}
constexpr std::optional<LightColorMode> parse_light_color_mode(std::string_view name) noexcept {
  for (auto mode : {LightColorMode::source, LightColorMode::tint, LightColorMode::solid, LightColorMode::ramp})
    if (light_color_mode_name(mode) == name) return mode;
  return {};
}
} // namespace vecto::core
