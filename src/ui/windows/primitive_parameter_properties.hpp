#pragma once

#include "vecto/core/document.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::ui::windows {

std::optional<std::string_view> primitive_parameter_property(
    core::PrimitiveKind kind, std::size_t index) noexcept;

// Canvas order differs from the numeric fields for Star/Polygon, and a few
// handles edit a coupled pair. Keep keying/reset aligned with the drag channels.
std::vector<std::string_view> primitive_handle_properties(
    core::PrimitiveKind kind, std::size_t index);

}  // namespace vecto::ui::windows
