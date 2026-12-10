#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class InvertColorsChannels : std::uint8_t { together, per_channel };
inline constexpr std::array<std::string_view, 2> invert_colors_channels_labels{"RGB Together", "Per Channel"};
std::string_view invert_colors_channels_name(InvertColorsChannels value) noexcept;
std::optional<InvertColorsChannels> parse_invert_colors_channels(std::string_view value) noexcept;

struct InvertColorsSettings final {
  InvertColorsChannels channels{InvertColorsChannels::together};
  double amount{1.0};
  double red{1.0};
  double green{1.0};
  double blue{1.0};
  double alpha{0.0};
  friend bool operator==(const InvertColorsSettings&, const InvertColorsSettings&) = default;
};

struct InvertColorsPatch final {
  std::optional<InvertColorsChannels> channels;
  std::optional<double> amount, red, green, blue, alpha;
  friend bool operator==(const InvertColorsPatch&, const InvertColorsPatch&) = default;
};

void apply_invert_colors_patch(InvertColorsSettings& value, const InvertColorsPatch& patch) noexcept;
bool valid_invert_colors(const InvertColorsSettings& value) noexcept;

} // namespace vecto::core
