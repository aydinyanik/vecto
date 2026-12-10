#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

// The remaining RGB channel is unshifted and composited normally at the bottom.
// Split channels are ordered as named: first above the base, second on top.
enum class ChromaticAberrationChannels : std::uint8_t { red_green, red_blue, green_blue };

inline constexpr std::array<std::string_view, 3> kChromaticAberrationChannelNames{
    "red_green", "red_blue", "green_blue"};

inline std::string_view chromatic_aberration_channels_name(ChromaticAberrationChannels value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < kChromaticAberrationChannelNames.size()
      ? kChromaticAberrationChannelNames[index] : std::string_view{};
}

inline std::optional<ChromaticAberrationChannels> parse_chromatic_aberration_channels(
    std::string_view value) noexcept {
  for (std::size_t i = 0; i < kChromaticAberrationChannelNames.size(); ++i)
    if (value == kChromaticAberrationChannelNames[i])
      return static_cast<ChromaticAberrationChannels>(i);
  return std::nullopt;
}

}  // namespace vecto::core
