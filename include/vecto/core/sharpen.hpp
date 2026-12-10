#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Unsharp Mask adds back the detail a low-pass removes. Smart Sharpen picks the
// low-pass shape to undo (Gaussian, lens disk or motion line) and adds noise,
// halo and tonal controls. Richardson-Lucy iteratively deconvolves that blur in
// linear light. All three apply their detail to perceptually encoded tones.
enum class SharpenMode { unsharp_mask, smart, richardson_lucy };
enum class SharpenRemove { gaussian, lens, motion };
inline constexpr std::array<std::string_view, 3> sharpen_mode_names{"unsharp_mask", "smart", "richardson_lucy"};
inline constexpr std::array<std::string_view, 3> sharpen_mode_labels{"Unsharp Mask", "Smart Sharpen", "Richardson\u2013Lucy"};
inline constexpr std::array<std::string_view, 3> sharpen_remove_names{"gaussian", "lens", "motion"};
inline constexpr std::array<std::string_view, 3> sharpen_remove_labels{"Gaussian Blur", "Lens Blur", "Motion Blur"};
[[nodiscard]] std::string_view sharpen_mode_name(SharpenMode) noexcept;
[[nodiscard]] std::optional<SharpenMode> parse_sharpen_mode(std::string_view) noexcept;
[[nodiscard]] std::string_view sharpen_remove_name(SharpenRemove) noexcept;
[[nodiscard]] std::optional<SharpenRemove> parse_sharpen_remove(std::string_view) noexcept;
struct SharpenSettings final {
  double amount{1.0};          // Detail gain; 1 adds the removed (or deconvolved) detail once.
  double radius{1.0};          // Owner-local units: Gaussian sigma, disk radius or half motion length.
  double threshold{0.0};       // Encoded tone difference left unsharpened (Unsharp Mask).
  double reduce_noise{0.1};    // Soft coring of faint detail; damps the Richardson-Lucy ratio.
  double halo{0.5};            // Pull overshoot back toward the local tone range.
  double angle{0.0};           // Motion direction in degrees (Motion Blur).
  double iterations{10.0};     // Richardson-Lucy updates; a fraction blends the last one.
  double shadow_fade{0.0}, highlight_fade{0.0}, tonal_width{0.5};
  SharpenMode mode{SharpenMode::unsharp_mask};
  SharpenRemove remove{SharpenRemove::gaussian};
  bool luminance_only{true};   // Sharpen luminance only, avoiding color fringes.
  friend bool operator==(const SharpenSettings&, const SharpenSettings&) = default;
};
struct SharpenPatch final {
  std::optional<double> amount, radius, threshold, reduce_noise, halo, angle, iterations, shadow_fade, highlight_fade,
      tonal_width;
  std::optional<SharpenMode> mode{};
  std::optional<SharpenRemove> remove{};
  std::optional<bool> luminance_only{};
  friend bool operator==(const SharpenPatch&, const SharpenPatch&) = default;
};
struct SharpenParameter final {
  std::string_view property, label;
  double SharpenSettings::* member;
  std::optional<double> SharpenPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
// Every numeric parameter is a per-pixel Field target; Mask neutral 0 leaves the
// source unsharpened (zero Amount or Radius).
inline constexpr std::array<SharpenParameter, 10> kSharpenParameters{{
    {"sharpen.amount", "Amount", &SharpenSettings::amount, &SharpenPatch::amount, 0, 5, 0, 100, 1},
    {"sharpen.radius", "Radius", &SharpenSettings::radius, &SharpenPatch::radius, 0, 250, 0, 1, .1},
    {"sharpen.threshold", "Threshold", &SharpenSettings::threshold, &SharpenPatch::threshold, 0, 1, 0, 255, 1},
    {"sharpen.angle", "Angle", &SharpenSettings::angle, &SharpenPatch::angle, -180, 180, 0, 1, 1},
    {"sharpen.iterations", "Iterations", &SharpenSettings::iterations, &SharpenPatch::iterations, 0, 100, 0, 1, 1},
    {"sharpen.reduce_noise", "Reduce Noise", &SharpenSettings::reduce_noise, &SharpenPatch::reduce_noise, 0, 1, 0, 100, 1},
    {"sharpen.halo", "Halo Suppression", &SharpenSettings::halo, &SharpenPatch::halo, 0, 1, 0, 100, 1},
    {"sharpen.shadow_fade", "Shadow Fade", &SharpenSettings::shadow_fade, &SharpenPatch::shadow_fade, 0, 1, 0, 100, 1},
    {"sharpen.highlight_fade", "Highlight Fade", &SharpenSettings::highlight_fade, &SharpenPatch::highlight_fade, 0, 1, 0, 100, 1},
    {"sharpen.tonal_width", "Tonal Width", &SharpenSettings::tonal_width, &SharpenPatch::tonal_width, 0, 1, 0, 100, 1},
}};
[[nodiscard]] bool sharpen_parameter_applies(const SharpenSettings&, std::string_view property) noexcept;
void apply_sharpen_patch(SharpenSettings&, const SharpenPatch&);
[[nodiscard]] bool valid_sharpen(const SharpenSettings&) noexcept;
} // namespace vecto::core
