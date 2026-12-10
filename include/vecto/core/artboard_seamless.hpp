#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// Seamless artboards (docs/features/procedural-materials.md, section 7): on a
// seamless axis, content crossing an artboard edge also draws on the opposite
// side, and FX with Wrap Edges and Seamless noise read the artboard as a
// periodic image, so the artboard tiles without seams. A static artboard
// setting: it is not animated.
namespace vecto::core {

enum class ArtboardSeamless : std::uint8_t { off, both, horizontal, vertical };

inline constexpr std::array<std::string_view, 4> kArtboardSeamlessNames{"off", "both", "horizontal", "vertical"};

[[nodiscard]] constexpr std::string_view artboard_seamless_name(ArtboardSeamless value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kArtboardSeamlessNames.size() ? kArtboardSeamlessNames[index] : std::string_view{};
}

[[nodiscard]] constexpr std::optional<ArtboardSeamless> parse_artboard_seamless(std::string_view value) noexcept {
  for (std::size_t index = 0; index < kArtboardSeamlessNames.size(); ++index) {
    if (kArtboardSeamlessNames[index] == value) return static_cast<ArtboardSeamless>(index);
  }
  return std::nullopt;
}

[[nodiscard]] constexpr bool artboard_repeats_horizontally(ArtboardSeamless value) noexcept {
  return value == ArtboardSeamless::both || value == ArtboardSeamless::horizontal;
}

[[nodiscard]] constexpr bool artboard_repeats_vertically(ArtboardSeamless value) noexcept {
  return value == ArtboardSeamless::both || value == ArtboardSeamless::vertical;
}

} // namespace vecto::core
