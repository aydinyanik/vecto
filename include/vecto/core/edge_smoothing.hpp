#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
struct ImagePixels;
enum class EdgeSmoothingMode { classic_mlaa, anime_mlaa, smaa_1x, coherence_enhancing_diffusion };
inline constexpr std::array<std::string_view, 4> edge_smoothing_mode_names{
    "classic_mlaa", "anime_mlaa", "smaa_1x", "coherence_enhancing_diffusion"};
inline constexpr std::array<std::string_view, 4> edge_smoothing_mode_labels{
    "Classic MLAA", "Anime MLAA", "SMAA 1x", "Coherence-enhancing Diffusion"};
[[nodiscard]] std::string_view edge_smoothing_mode_name(EdgeSmoothingMode) noexcept;
[[nodiscard]] std::optional<EdgeSmoothingMode> parse_edge_smoothing_mode(std::string_view) noexcept;
struct EdgeSmoothingSettings final {
  EdgeSmoothingMode mode{EdgeSmoothingMode::smaa_1x};
  double amount{1}, threshold{.1}, smoothness{1}, gamma{1}, temporal_stability{.5}, pixel_size{1};
  double diffusion_time{2}, noise_scale{.7}, integration_scale{2}, coherence{.25};
  bool operator==(const EdgeSmoothingSettings&) const = default;
};
struct EdgeSmoothingPatch final {
  std::optional<EdgeSmoothingMode> mode;
  std::optional<double> amount, threshold, smoothness, gamma, temporal_stability, pixel_size;
  std::optional<double> diffusion_time, noise_scale, integration_scale, coherence;
  bool operator==(const EdgeSmoothingPatch&) const = default;
};
struct EdgeSmoothingParameter final {
  std::string_view property, label, tooltip;
  double EdgeSmoothingSettings::* member;
  std::optional<double> EdgeSmoothingPatch::* patch;
  double minimum, maximum, display_scale;
  std::string_view suffix;
};
inline constexpr std::array<EdgeSmoothingParameter, 10> kEdgeSmoothingParameters{{
    {"edge_smoothing.amount", "Amount", "Blend the smoothed result with the input. Zero preserves the input.",
      &EdgeSmoothingSettings::amount, &EdgeSmoothingPatch::amount, 0, 1, 100, " %"},
    {"edge_smoothing.threshold", "Edge Threshold", "Minimum color or coverage difference to reconstruct an edge.",
      &EdgeSmoothingSettings::threshold, &EdgeSmoothingPatch::threshold, .001, 1, 100, " %"},
    {"edge_smoothing.smoothness", "Smoothness", "Anime MLAA reconstruction width; larger values soften staircase transitions.",
      &EdgeSmoothingSettings::smoothness, &EdgeSmoothingPatch::smoothness, .5, 2, 100, " %"},
    {"edge_smoothing.gamma", "Blend Gamma", "Anime MLAA color blending exponent in linear working RGB. Alpha remains coverage.",
      &EdgeSmoothingSettings::gamma, &EdgeSmoothingPatch::gamma, .25, 4, 100, " %"},
    {"edge_smoothing.temporal_stability", "Temporal Stability", "Stabilize edge weights using motion-matched preceding-frame input. Reject cuts and unreliable motion.",
      &EdgeSmoothingSettings::temporal_stability, &EdgeSmoothingPatch::temporal_stability, 0, 1, 100, " %"},
    {"edge_smoothing.pixel_size", "Pixel Size", "Size of one source pixel in pre-enlarged pixel art or frames. Smoothing runs on that block grid; 1 px uses every pixel.",
      &EdgeSmoothingSettings::pixel_size, &EdgeSmoothingPatch::pixel_size, 1, 64, 1, " px"},
    {"edge_smoothing.diffusion_time", "Diffusion Time", "Duration of diffusion along coherent edges. Higher values smooth farther; zero preserves the input.",
      &EdgeSmoothingSettings::diffusion_time, &EdgeSmoothingPatch::diffusion_time, 0, 10, 1, ""},
    {"edge_smoothing.noise_scale", "Noise Scale", "Source-pixel scale of noise suppressed when estimating edge directions; does not pre-blur the output.",
      &EdgeSmoothingSettings::noise_scale, &EdgeSmoothingPatch::noise_scale, 0, 3, 1, " px"},
    {"edge_smoothing.integration_scale", "Integration Scale", "Source-pixel neighborhood used to align edge directions in the structure tensor.",
      &EdgeSmoothingSettings::integration_scale, &EdgeSmoothingPatch::integration_scale, .5, 8, 1, " px"},
    {"edge_smoothing.coherence", "Coherence", "Required directional coherence. Higher values restrict diffusion to more consistently aligned edges.",
      &EdgeSmoothingSettings::coherence, &EdgeSmoothingPatch::coherence, .01, 1, 100, " %"},
}};
[[nodiscard]] bool edge_smoothing_parameter_applies(const EdgeSmoothingSettings&, std::string_view) noexcept;
void apply_edge_smoothing_patch(EdgeSmoothingSettings&, const EdgeSmoothingPatch&);
[[nodiscard]] bool valid_edge_smoothing(const EdgeSmoothingSettings&) noexcept;
// Pixel Size sampling: estimates the block size of artwork enlarged as blocks from
// an image-pixel region (nearest or lightly filtered upscales, non-integer factors).
// Returns nullopt unless one size clearly stands out (flat, unenlarged or too
// small regions); a 64 x 64 pixel region suits softened, non-integer upscales.
[[nodiscard]] std::optional<double> estimate_pixel_size(const ImagePixels&, int x, int y, int width, int height);
} // namespace vecto::core
