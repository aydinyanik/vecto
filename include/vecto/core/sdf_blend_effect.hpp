#pragma once
#include "vecto/core/blend_color_space.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Exact keeps a separate distance field per object; Fast tags all objects in one
// ID image, so its cost does not grow with the object count.
enum class SdfBlendMode { exact, fast };
inline constexpr std::array<std::string_view, 2> sdf_blend_mode_names{"exact", "fast"};
inline constexpr std::array<std::string_view, 2> sdf_blend_mode_labels{"Exact", "Fast"};
[[nodiscard]] std::string_view sdf_blend_mode_name(SdfBlendMode) noexcept;
[[nodiscard]] std::optional<SdfBlendMode> parse_sdf_blend_mode(std::string_view) noexcept;
// Color Interpolation: the Blend tool's six spaces, in the same order, plus
// Pigment (spectral Kubelka-Munk mixing, so blue and yellow make green).
enum class SdfBlendColorSpace : std::uint8_t { oklch, oklab, lab, lch, srgb, linear_srgb, pigment };
static_assert(static_cast<int>(BlendColorSpace::linear_srgb) == static_cast<int>(SdfBlendColorSpace::linear_srgb));
inline constexpr auto sdf_blend_color_space_names = [] {
  std::array<std::string_view, kBlendColorSpaceNames.size() + 1> result{};
  for (std::size_t i = 0; i < kBlendColorSpaceNames.size(); ++i) result[i] = kBlendColorSpaceNames[i];
  result.back() = "pigment";
  return result;
}();
inline constexpr auto sdf_blend_color_space_labels = [] {
  std::array<std::string_view, kBlendColorSpaceLabels.size() + 1> result{};
  for (std::size_t i = 0; i < kBlendColorSpaceLabels.size(); ++i) result[i] = kBlendColorSpaceLabels[i];
  result.back() = "Pigment";
  return result;
}();
// How colors blend where objects overlap (Exact mode). Edge Depth blends from each
// edge over the Color Blend width; Full Overlap spans the gradient across the
// whole overlap, independent of Distance.
enum class SdfBlendOverlap : std::uint8_t { edge_depth, full_overlap };
inline constexpr std::array<std::string_view, 2> sdf_blend_overlap_names{"edge_depth", "full_overlap"};
inline constexpr std::array<std::string_view, 2> sdf_blend_overlap_labels{"Edge Depth", "Full Overlap"};
[[nodiscard]] std::string_view sdf_blend_overlap_name(SdfBlendOverlap) noexcept;
[[nodiscard]] std::optional<SdfBlendOverlap> parse_sdf_blend_overlap(std::string_view) noexcept;
[[nodiscard]] std::string_view sdf_blend_color_space_name(SdfBlendColorSpace) noexcept;
[[nodiscard]] std::optional<SdfBlendColorSpace> parse_sdf_blend_color_space(std::string_view) noexcept;
struct SdfBlendSettings final {
  double distance{8.0};     // Fusion distance in owner units (world units on an FX Layer).
  double strength{0.5};     // Blend Strength: smoothing = distance * strength.
  double color_blend{1.0};  // Zero keeps each object's own color with a hard seam.
  SdfBlendMode mode{SdfBlendMode::exact};
  SdfBlendColorSpace color_space{SdfBlendColorSpace::pigment};
  SdfBlendOverlap overlap{SdfBlendOverlap::full_overlap};
  friend bool operator==(const SdfBlendSettings&, const SdfBlendSettings&) = default;
};
struct SdfBlendPatch final {
  std::optional<double> distance, strength, color_blend;
  std::optional<SdfBlendMode> mode{};
  std::optional<SdfBlendColorSpace> color_space{};
  std::optional<SdfBlendOverlap> overlap{};
  friend bool operator==(const SdfBlendPatch&, const SdfBlendPatch&) = default;
};
struct SdfBlendParameter final {
  std::string_view property, label;
  double SdfBlendSettings::* member;
  std::optional<double> SdfBlendPatch::* patch;
  double minimum, maximum, neutral, display_scale, scrub_step;
};
inline constexpr std::array<SdfBlendParameter, 3> kSdfBlendParameters{{
    {"sdf_blend.distance", "Distance", &SdfBlendSettings::distance, &SdfBlendPatch::distance, 0, 1000, 0, 1, 1},
    {"sdf_blend.strength", "Blend Strength", &SdfBlendSettings::strength, &SdfBlendPatch::strength, 0, 1, 0, 100, 1},
    {"sdf_blend.color_blend", "Color Blend", &SdfBlendSettings::color_blend, &SdfBlendPatch::color_blend, 0, 1, 0, 100, 1},
}};
void apply_sdf_blend_patch(SdfBlendSettings&, const SdfBlendPatch&);
[[nodiscard]] bool valid_sdf_blend(const SdfBlendSettings&) noexcept;
// Largest reach of the smooth union past the union of its sources, in effect units.
[[nodiscard]] double sdf_blend_support(double distance, double strength) noexcept;
} // namespace vecto::core
