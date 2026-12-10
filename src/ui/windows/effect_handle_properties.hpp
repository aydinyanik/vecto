#pragma once

#include <array>
#include <optional>
#include <string_view>
#include <vector>
#include "transform_handle_widget.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/document_value_types.hpp"

namespace vecto::core { struct EffectEntry; struct EffectProperties; }
namespace vecto::ui::windows {
// Authored channels shared by the canvas key gesture and its context menu.
[[nodiscard]] std::optional<std::array<std::string_view, 2>> effect_center_property_names(
    const core::EffectEntry&, bool second);
[[nodiscard]] std::vector<std::string_view> effect_handle_property_names(const core::EffectEntry&, TransformHandle);
// `source`: a Corner Pin's incoming rectangle (Destinations corners reset onto it).
[[nodiscard]] core::EffectProperties effect_handle_reset_properties(const core::EffectEntry&, TransformHandle, core::Rect source = {});
[[nodiscard]] core::Point constrain_corner_pin_delta(const std::array<core::Point, 4>& world_quad,
    TransformHandle, core::Point world_delta);
[[nodiscard]] core::CornerPinPatch corner_pin_handle_patch(const core::CornerPinSettings& start,
    const core::CornerPinSettings& current, TransformHandle, core::Point delta, bool preserve_direction = false);
[[nodiscard]] core::CornerPinPatch corner_pin_reset_patch(TransformHandle, core::CornerPinCoordinateMode, core::Rect source);
}
