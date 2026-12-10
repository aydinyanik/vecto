#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// The output part of a multi-part generator an entry paints (Bezier Handles' Anchors,
// Handles and Lines); `all` entries paint every part. Structural, like entry order.
enum class AppearancePart : std::uint8_t { all, anchors, handles, lines };
inline constexpr std::array<std::string_view, 4> kAppearancePartNames{"all", "anchors", "handles", "lines"};
[[nodiscard]] constexpr std::string_view appearance_part_name(AppearancePart value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kAppearancePartNames.size() ? kAppearancePartNames[index] : std::string_view{};
}
[[nodiscard]] constexpr std::optional<AppearancePart> parse_appearance_part(std::string_view value) noexcept {
  for (std::size_t index = 0; index < kAppearancePartNames.size(); ++index)
    if (kAppearancePartNames[index] == value) return static_cast<AppearancePart>(index);
  return std::nullopt;
}

}  // namespace vecto::core
