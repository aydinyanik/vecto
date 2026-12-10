#pragma once
#include "vecto/core/raster_transform.hpp"
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class StMapChannel { red, green, blue, alpha, hue, saturation_hsl, lightness, saturation_hsv, value, luminance };
inline constexpr std::array<std::string_view, 10> st_map_channel_names{
    "red", "green", "blue", "alpha", "hue", "saturation_hsl", "lightness", "saturation_hsv", "value", "luminance"};
inline constexpr std::array<std::string_view, 10> st_map_channel_labels{
    "Red", "Green", "Blue", "Alpha", "Hue", "Saturation (HSL)", "Lightness", "Saturation (HSV)", "Value", "Luminance"};
std::string_view st_map_channel_name(StMapChannel) noexcept;
std::optional<StMapChannel> parse_st_map_channel(std::string_view) noexcept;
struct StMapSettings final {
  StMapChannel u_channel{StMapChannel::red}, v_channel{StMapChannel::green};
  RasterTransformEdge edge{RasterTransformEdge::transparent};
  bool flip_v{};
  double amount{1}, offset_x{}, offset_y{}, rotation{}, scale_x{1}, scale_y{1};
  double frame_width{}, frame_height{}; // Zero fits the evaluated UV source on that axis.
  friend bool operator==(const StMapSettings&, const StMapSettings&) = default;
};
struct StMapPatch final {
  std::optional<StMapChannel> u_channel, v_channel;
  std::optional<RasterTransformEdge> edge;
  std::optional<bool> flip_v;
  std::optional<double> amount, offset_x, offset_y, rotation, scale_x, scale_y, frame_width, frame_height;
  friend bool operator==(const StMapPatch&, const StMapPatch&) = default;
};
struct StMapParameter final {
  std::string_view property, label;
  double StMapSettings::* member;
  std::optional<double> StMapPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool field;
};
inline constexpr std::array<StMapParameter, 8> kStMapParameters{{
    {"st_map.amount", "Amount", &StMapSettings::amount, &StMapPatch::amount, 0, 1, 0, 100, 1, true},
    {"st_map.offset_x", "Offset U", &StMapSettings::offset_x, &StMapPatch::offset_x, -100, 100, 0, 100, 1, true},
    {"st_map.offset_y", "Offset V", &StMapSettings::offset_y, &StMapPatch::offset_y, -100, 100, 0, 100, 1, true},
    {"st_map.rotation", "Rotation", &StMapSettings::rotation, &StMapPatch::rotation, -36000, 36000, 0, 1, 1, true},
    {"st_map.scale_x", "Scale U", &StMapSettings::scale_x, &StMapPatch::scale_x, .01, 100, 1, 100, 1, true},
    {"st_map.scale_y", "Scale V", &StMapSettings::scale_y, &StMapPatch::scale_y, .01, 100, 1, 100, 1, true},
    {"st_map.frame_width", "UV Frame Width", &StMapSettings::frame_width, &StMapPatch::frame_width, 0, 10000, 0, 1, 1, false},
    {"st_map.frame_height", "UV Frame Height", &StMapSettings::frame_height, &StMapPatch::frame_height, 0, 10000, 0, 1, 1, false},
}};
void apply_st_map_patch(StMapSettings&, const StMapPatch&);
[[nodiscard]] bool valid_st_map(const StMapSettings&) noexcept;
} // namespace vecto::core
