#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class VideoDenoiseApplyTo { image, key_only };
enum class VideoDenoiseQuality { fast, balanced, best };
inline constexpr std::array<std::string_view, 2> video_denoise_apply_to_names{"image", "key_only"};
inline constexpr std::array<std::string_view, 2> video_denoise_apply_to_labels{"Image", "Key Only"};
inline constexpr std::array<std::string_view, 3> video_denoise_quality_names{"fast", "balanced", "best"};
inline constexpr std::array<std::string_view, 3> video_denoise_quality_labels{"Fast", "Balanced", "Best"};
struct VideoDenoiseSettings final {
  VideoDenoiseApplyTo apply_to{VideoDenoiseApplyTo::image};
  VideoDenoiseQuality quality{VideoDenoiseQuality::balanced};
  // Provisional tuning defaults; all values are normalized, displayed as percent.
  double strength{0.5}, chroma_strength{1.0}, detail{0.75};
  bool show_difference{false}, auto_gain{true};
  friend bool operator==(const VideoDenoiseSettings&, const VideoDenoiseSettings&) = default;
};
struct VideoDenoisePatch final {
  std::optional<VideoDenoiseApplyTo> apply_to;
  std::optional<VideoDenoiseQuality> quality;
  std::optional<double> strength, chroma_strength, detail;
  std::optional<bool> show_difference, auto_gain;
  friend bool operator==(const VideoDenoisePatch&, const VideoDenoisePatch&) = default;
};
struct VideoDenoiseParameter final {
  std::string_view property, label;
  double VideoDenoiseSettings::* member;
  std::optional<double> VideoDenoisePatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
inline constexpr std::array<VideoDenoiseParameter, 3> kVideoDenoiseParameters{{
  {"video_denoise.strength", "Strength", &VideoDenoiseSettings::strength, &VideoDenoisePatch::strength, 0, 1, 0, 100, 1},
  {"video_denoise.chroma_strength", "Chroma Strength", &VideoDenoiseSettings::chroma_strength, &VideoDenoisePatch::chroma_strength, 0, 1, 0, 100, 1},
  {"video_denoise.detail", "Detail", &VideoDenoiseSettings::detail, &VideoDenoisePatch::detail, 0, 1, 1, 100, 1},
}};
[[nodiscard]] std::string_view video_denoise_apply_to_name(VideoDenoiseApplyTo) noexcept;
[[nodiscard]] std::optional<VideoDenoiseApplyTo> parse_video_denoise_apply_to(std::string_view) noexcept;
[[nodiscard]] std::string_view video_denoise_quality_name(VideoDenoiseQuality) noexcept;
[[nodiscard]] std::optional<VideoDenoiseQuality> parse_video_denoise_quality(std::string_view) noexcept;
void apply_video_denoise_patch(VideoDenoiseSettings&, const VideoDenoisePatch&);
[[nodiscard]] bool valid_video_denoise(const VideoDenoiseSettings&) noexcept;
} // namespace vecto::core
