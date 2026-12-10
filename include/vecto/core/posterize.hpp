#pragma once
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class PosterizeChannels { together, per_channel };
inline constexpr std::array<std::string_view, 2> posterize_channels_names{"together", "per_channel"};
inline constexpr std::array<std::string_view, 2> posterize_channels_labels{"RGB Together", "Per Channel"};
constexpr std::string_view posterize_channels_name(PosterizeChannels value) {
  const auto index = static_cast<std::size_t>(value);
  return index < posterize_channels_names.size() ? posterize_channels_names[index] : "";
}
constexpr std::optional<PosterizeChannels> parse_posterize_channels(std::string_view value) {
  for (std::size_t i = 0; i < posterize_channels_names.size(); ++i)
    if (posterize_channels_names[i] == value) return static_cast<PosterizeChannels>(i);
  return std::nullopt;
}
inline constexpr double kPosterizeMinLevels = 2, kPosterizeMaxLevels = 256;

// Level counts per bounded encoded-sRGB channel. They stay fractional in intent so
// Smooth Levels can animate continuously; the renderer rounds them per pixel, after
// Field interpolation, unless Smooth Levels is on. Every level count is kept in
// either Channels mode, so switching modes never loses values or tracks.
struct PosterizeSettings final {
  PosterizeChannels channels{PosterizeChannels::together};
  double levels{4}, red_levels{4}, green_levels{4}, blue_levels{4};
  bool smooth{};
  friend bool operator==(const PosterizeSettings&, const PosterizeSettings&) = default;
};
struct PosterizePatch final {
  std::optional<PosterizeChannels> channels;
  std::optional<double> levels, red_levels, green_levels, blue_levels;
  std::optional<bool> smooth;
  friend bool operator==(const PosterizePatch&, const PosterizePatch&) = default;
};
inline void apply_posterize_patch(PosterizeSettings& value, const PosterizePatch& patch) {
  if (patch.channels) value.channels = *patch.channels;
  if (patch.levels) value.levels = *patch.levels;
  if (patch.red_levels) value.red_levels = *patch.red_levels;
  if (patch.green_levels) value.green_levels = *patch.green_levels;
  if (patch.blue_levels) value.blue_levels = *patch.blue_levels;
  if (patch.smooth) value.smooth = *patch.smooth;
}
inline bool valid_posterize_levels(double value) {
  return std::isfinite(value) && value >= kPosterizeMinLevels && value <= kPosterizeMaxLevels;
}
inline bool valid_posterize(const PosterizeSettings& value) {
  return !posterize_channels_name(value.channels).empty() && valid_posterize_levels(value.levels) &&
      valid_posterize_levels(value.red_levels) && valid_posterize_levels(value.green_levels) &&
      valid_posterize_levels(value.blue_levels);
}
} // namespace vecto::core
