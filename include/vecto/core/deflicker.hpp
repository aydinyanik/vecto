#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
// Temporal flicker removal over a motion-matched window of neighbouring frames.
// Lighting corrects smooth brightness and color changes (exposure, mains and
// fluorescent light, rolling bands, white balance) by a spatially smooth gain;
// Detail replaces short-lived structure (boiling lines, shimmering texture)
// with the robust consensus of the aligned window. Real changes, occlusions and
// cuts are left alone. Region Size is in document units.
enum class DeflickerMotion { automatic, input, original };
inline constexpr auto deflicker_motion_names = std::array<std::string_view, 3>{"automatic", "input", "original"};
inline constexpr auto deflicker_motion_labels = std::array<std::string_view, 3>{"Automatic", "Input", "Original"};
constexpr std::string_view deflicker_motion_name(DeflickerMotion value) noexcept {
  const auto i = static_cast<std::size_t>(value);
  return i < deflicker_motion_names.size() ? deflicker_motion_names[i] : std::string_view{};
}
constexpr std::optional<DeflickerMotion> parse_deflicker_motion(std::string_view text) noexcept {
  for (std::size_t i = 0; i < deflicker_motion_names.size(); ++i)
    if (text == deflicker_motion_names[i]) return static_cast<DeflickerMotion>(i);
  return std::nullopt;
}
inline constexpr int kDeflickerMaxWindow = 8; // Neighbouring frames on each side.
struct DeflickerSettings final {
  double strength{1.0};    // Mix of the corrected result over the input.
  double window{3.0};      // Neighbouring frames on each side that vote.
  double lighting{1.0};    // Smooth brightness/color flicker correction.
  double color{1.0};       // Per-channel share of the lighting correction; 0 = luminance only.
  double region{64.0};     // Spatial scale of the lighting correction.
  double detail{0.5};      // Short-lived structure replaced by the window consensus.
  double tolerance{0.5};   // Aligned differences still treated as flicker.
  DeflickerMotion motion{DeflickerMotion::automatic};
  friend bool operator==(const DeflickerSettings&, const DeflickerSettings&) = default;
};
struct DeflickerPatch final {
  std::optional<double> strength, window, lighting, color, region, detail, tolerance;
  std::optional<DeflickerMotion> motion;
  friend bool operator==(const DeflickerPatch&, const DeflickerPatch&) = default;
};
struct DeflickerParameter final {
  std::string_view property, label;
  double DeflickerSettings::* member;
  std::optional<double> DeflickerPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
  bool length; // Document-unit length, scaled to raster pixels by the renderer.
};
inline constexpr std::array<DeflickerParameter, 7> kDeflickerParameters{{
    {"deflicker.strength", "Strength", &DeflickerSettings::strength, &DeflickerPatch::strength, 0, 1, 0, 100, 1, false},
    {"deflicker.window", "Window", &DeflickerSettings::window, &DeflickerPatch::window, 1, kDeflickerMaxWindow, 1, 1, 0.1, false},
    {"deflicker.lighting", "Lighting", &DeflickerSettings::lighting, &DeflickerPatch::lighting, 0, 1, 0, 100, 1, false},
    {"deflicker.color", "Color Flicker", &DeflickerSettings::color, &DeflickerPatch::color, 0, 1, 0, 100, 1, false},
    {"deflicker.region", "Region Size", &DeflickerSettings::region, &DeflickerPatch::region, 4, 4096, 4, 1, 1, true},
    {"deflicker.detail", "Detail", &DeflickerSettings::detail, &DeflickerPatch::detail, 0, 1, 0, 100, 1, false},
    {"deflicker.tolerance", "Change Tolerance", &DeflickerSettings::tolerance, &DeflickerPatch::tolerance, 0, 1, 0, 100, 1, false},
}};
void apply_deflicker_patch(DeflickerSettings&, const DeflickerPatch&);
[[nodiscard]] bool valid_deflicker(const DeflickerSettings&) noexcept;
// The neighbouring frames on each side that the evaluator captures.
[[nodiscard]] int deflicker_window_frames(double window_support) noexcept;
} // namespace vecto::core
