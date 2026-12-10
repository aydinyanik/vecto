#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// Renderer-independent compositing intent shared by objects, appearance entries,
// and effects. Values are named explicitly in persistence; enum ordinals are not
// part of the document format.
enum class BlendMode : std::uint8_t {
  normal,
  pigment,
  darken,
  multiply,
  color_burn,
  linear_burn,
  darker_color,
  lighten,
  screen,
  color_dodge,
  add,
  lighter_color,
  overlay,
  soft_light,
  hard_light,
  vivid_light,
  linear_light,
  pin_light,
  hard_mix,
  difference,
  exclusion,
  subtract,
  divide,
  hue,
  saturation,
  color,
  luminosity,
  average,
  negation,
  reflect,
  glow,
  contrast_negate,
  erase,
  pass_through,
};

inline constexpr std::array<BlendMode, 33> kBlendModes{
    BlendMode::normal, BlendMode::pigment,
    BlendMode::darken, BlendMode::multiply, BlendMode::color_burn,
    BlendMode::linear_burn, BlendMode::darker_color,
    BlendMode::lighten, BlendMode::screen, BlendMode::color_dodge,
    BlendMode::add, BlendMode::lighter_color,
    BlendMode::overlay, BlendMode::soft_light, BlendMode::hard_light,
    BlendMode::vivid_light, BlendMode::linear_light, BlendMode::pin_light,
    BlendMode::hard_mix,
    BlendMode::difference, BlendMode::exclusion, BlendMode::subtract,
    BlendMode::divide,
    BlendMode::hue, BlendMode::saturation, BlendMode::color,
    BlendMode::luminosity,
    BlendMode::average, BlendMode::negation, BlendMode::reflect,
    BlendMode::glow, BlendMode::contrast_negate, BlendMode::erase};

[[nodiscard]] std::string_view blend_mode_name(BlendMode mode) noexcept;
[[nodiscard]] std::string_view blend_mode_display_name(BlendMode mode) noexcept;
[[nodiscard]] std::optional<BlendMode> parse_blend_mode(std::string_view name) noexcept;
[[nodiscard]] bool is_public_blend_mode(BlendMode mode) noexcept;

// Document-wide domain of the blend formula. Perceptual evaluates B(s, d) on
// encoded sRGB channels, as design tools and browsers do; Linear evaluates it on
// linear working channels. Coverage compositing, Normal, Add and Erase stay
// linear in both. Evaluation input, not a per-object or animated property.
enum class BlendModeSpace : std::uint8_t { perceptual, linear };
inline constexpr std::array<BlendModeSpace, 2> kBlendModeSpaces{
    BlendModeSpace::perceptual, BlendModeSpace::linear};
[[nodiscard]] constexpr std::string_view blend_mode_space_name(BlendModeSpace space) noexcept {
  return space == BlendModeSpace::linear ? "linear" : "perceptual";
}
[[nodiscard]] constexpr std::string_view blend_mode_space_label(BlendModeSpace space) noexcept {
  return space == BlendModeSpace::linear ? "Linear" : "Perceptual (sRGB)";
}
[[nodiscard]] constexpr std::optional<BlendModeSpace> parse_blend_mode_space(std::string_view name) noexcept {
  for (const auto space : kBlendModeSpaces)
    if (blend_mode_space_name(space) == name) return space;
  return std::nullopt;
}

namespace detail {
// Installed by BlendModeSpaceScope for the renderer thread drawing a scene.
inline thread_local BlendModeSpace active_blend_mode_space{BlendModeSpace::perceptual};
}  // namespace detail
[[nodiscard]] inline BlendModeSpace active_blend_mode_space() noexcept {
  return detail::active_blend_mode_space;
}
class BlendModeSpaceScope final {
 public:
  explicit BlendModeSpaceScope(BlendModeSpace space) noexcept
      : previous_(detail::active_blend_mode_space) { detail::active_blend_mode_space = space; }
  ~BlendModeSpaceScope() { detail::active_blend_mode_space = previous_; }
  BlendModeSpaceScope(const BlendModeSpaceScope&) = delete;
  BlendModeSpaceScope& operator=(const BlendModeSpaceScope&) = delete;
 private:
  BlendModeSpace previous_;
};

using AppearanceBlendMode = BlendMode;
using EffectBlendMode = BlendMode;

}  // namespace vecto::core
