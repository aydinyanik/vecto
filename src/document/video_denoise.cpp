#include "vecto/core/video_denoise.hpp"
#include <cmath>

namespace vecto::core {
namespace {
template <class Enum, std::size_t N>
std::string_view enum_name(Enum value, const std::array<std::string_view, N>& names) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : "";
}
template <class Enum, std::size_t N>
std::optional<Enum> parse_enum(std::string_view name, const std::array<std::string_view, N>& names) noexcept {
  for (std::size_t i = 0; i < names.size(); ++i)
    if (names[i] == name) return static_cast<Enum>(i);
  return std::nullopt;
}
} // namespace
std::string_view video_denoise_apply_to_name(VideoDenoiseApplyTo value) noexcept {
  return enum_name(value, video_denoise_apply_to_names);
}
std::optional<VideoDenoiseApplyTo> parse_video_denoise_apply_to(std::string_view value) noexcept {
  return parse_enum<VideoDenoiseApplyTo>(value, video_denoise_apply_to_names);
}
std::string_view video_denoise_quality_name(VideoDenoiseQuality value) noexcept {
  return enum_name(value, video_denoise_quality_names);
}
std::optional<VideoDenoiseQuality> parse_video_denoise_quality(std::string_view value) noexcept {
  return parse_enum<VideoDenoiseQuality>(value, video_denoise_quality_names);
}
void apply_video_denoise_patch(VideoDenoiseSettings& value, const VideoDenoisePatch& patch) {
  if (patch.apply_to) value.apply_to = *patch.apply_to;
  if (patch.quality) value.quality = *patch.quality;
  if (patch.show_difference) value.show_difference = *patch.show_difference;
  if (patch.auto_gain) value.auto_gain = *patch.auto_gain;
  for (const auto& field : kVideoDenoiseParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_video_denoise(const VideoDenoiseSettings& value) noexcept {
  if (video_denoise_apply_to_name(value.apply_to).empty() || video_denoise_quality_name(value.quality).empty()) return false;
  for (const auto& field : kVideoDenoiseParameters) {
    const double v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
} // namespace vecto::core
