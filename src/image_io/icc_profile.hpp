#pragma once
#include "vecto/core/color.hpp"
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vecto::image_io::detail {
// Identifies an embedded RGB matrix/TRC ICC profile by content, never by its
// description: D50-adapted colorants and all three tone curves must match one
// built-in editing profile. LUT-based, gray/CMYK, malformed or other profiles
// return nullopt and stay unresolved until explicitly assigned.
[[nodiscard]] std::optional<core::ColorProfile> identify_icc_profile(
    std::span<const std::uint8_t> icc) noexcept;
// Vecto-generated ICC v4 matrix/TRC display profile for a built-in editing profile,
// built from its published primaries (never a redistributed vendor profile).
// identify_icc_profile() recognizes the result as the same profile.
[[nodiscard]] std::vector<std::uint8_t> built_in_icc_profile(core::ColorProfile profile);
}  // namespace vecto::image_io::detail
