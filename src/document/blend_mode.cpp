#include "vecto/core/blend_mode.hpp"

#include <array>

namespace vecto::core {
namespace {
struct Name final {
  BlendMode mode;
  std::string_view persisted;
  std::string_view displayed;
};

constexpr std::array<Name, 34> names{{
    {BlendMode::normal, "normal", "Normal"},
    {BlendMode::pigment, "pigment", "Pigment"},
    {BlendMode::darken, "darken", "Darken"},
    {BlendMode::multiply, "multiply", "Multiply"},
    {BlendMode::color_burn, "color_burn", "Color Burn"},
    {BlendMode::linear_burn, "linear_burn", "Linear Burn"},
    {BlendMode::darker_color, "darker_color", "Darker Color"},
    {BlendMode::lighten, "lighten", "Lighten"},
    {BlendMode::screen, "screen", "Screen"},
    {BlendMode::color_dodge, "color_dodge", "Color Dodge"},
    {BlendMode::add, "add", "Add"},
    {BlendMode::lighter_color, "lighter_color", "Lighter Color"},
    {BlendMode::overlay, "overlay", "Overlay"},
    {BlendMode::soft_light, "soft_light", "Soft Light"},
    {BlendMode::hard_light, "hard_light", "Hard Light"},
    {BlendMode::vivid_light, "vivid_light", "Vivid Light"},
    {BlendMode::linear_light, "linear_light", "Linear Light"},
    {BlendMode::pin_light, "pin_light", "Pin Light"},
    {BlendMode::hard_mix, "hard_mix", "Hard Mix"},
    {BlendMode::difference, "difference", "Difference"},
    {BlendMode::exclusion, "exclusion", "Exclusion"},
    {BlendMode::subtract, "subtract", "Subtract"},
    {BlendMode::divide, "divide", "Divide"},
    {BlendMode::hue, "hue", "Hue"},
    {BlendMode::saturation, "saturation", "Saturation"},
    {BlendMode::color, "color", "Color"},
    {BlendMode::luminosity, "luminosity", "Luminosity"},
    {BlendMode::average, "average", "Average"},
    {BlendMode::negation, "negation", "Negation"},
    {BlendMode::reflect, "reflect", "Reflect"},
    {BlendMode::glow, "glow", "Glow"},
    {BlendMode::contrast_negate, "contrast_negate", "Contrast Negate"},
    {BlendMode::erase, "erase", "Erase"},
    {BlendMode::pass_through, "pass_through", "Pass Through"},
}};
}  // namespace

std::string_view blend_mode_name(BlendMode mode) noexcept {
  for (const auto& entry : names)
    if (entry.mode == mode) return entry.persisted;
  return "normal";
}

std::string_view blend_mode_display_name(BlendMode mode) noexcept {
  for (const auto& entry : names)
    if (entry.mode == mode) return entry.displayed;
  return "Normal";
}

std::optional<BlendMode> parse_blend_mode(std::string_view name) noexcept {
  for (const auto& entry : names)
    if (entry.persisted == name) return entry.mode;
  return std::nullopt;
}

bool is_public_blend_mode(BlendMode mode) noexcept {
  for (const auto candidate : kBlendModes)
    if (candidate == mode) return true;
  return false;
}

}  // namespace vecto::core
