#pragma once
#include "vecto/core/document_intents.hpp"
#include <initializer_list>
#include <optional>
#include <string_view>

namespace vecto::core {
inline std::string_view blend_spacing_name(BlendSpacingMode mode) noexcept {
  switch (mode) {
    case BlendSpacingMode::smooth_color: return "smooth-color";
    case BlendSpacingMode::specified_distance: return "specified-distance";
    case BlendSpacingMode::specified_steps: return "specified-steps";
  }
  return {};
}
inline std::optional<BlendSpacingMode> parse_blend_spacing(std::string_view value) noexcept {
  for (auto mode : {BlendSpacingMode::smooth_color, BlendSpacingMode::specified_distance,
                    BlendSpacingMode::specified_steps})
    if (value == blend_spacing_name(mode)) return mode;
  return std::nullopt;
}
} // namespace vecto::core
