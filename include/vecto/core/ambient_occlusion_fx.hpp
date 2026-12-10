#pragma once
#include "vecto/core/normal_map.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace vecto::core {
// Ambient Occlusion (FX > Texture) darkens pixels that surrounding higher ground
// shields from light (docs/features/texture-maps.md section 4). Height is the Source
// Channel times Depth, in owner-local units. For each of Directions evenly spaced
// directions, samples step outward to Distance and track the highest horizon above
// the pixel; that direction's occlusion is the sine of its horizon angle, with
// Falloff weakening distant occluders. The result is 1 minus Intensity times the mean
// occlusion, clamped to 0-1, keeping the input's alpha and bounds. White is open.
struct AmbientOcclusionSettings final {
  NormalMapSource source{NormalMapSource::luma};
  double depth{4.0};      // Owner-local height of a white source value.
  double distance{16.0};  // Owner-local reach of the horizon search.
  std::int32_t directions{16};
  double falloff{0.5};    // 0-1: at 1 an occluder's weight falls to zero at Distance.
  double intensity{1.0};  // 0-4.
  friend bool operator==(const AmbientOcclusionSettings&, const AmbientOcclusionSettings&) = default;
};

struct AmbientOcclusionPatch final {
  std::optional<NormalMapSource> source;
  std::optional<double> depth;
  std::optional<double> distance;
  std::optional<std::int32_t> directions;
  std::optional<double> falloff;
  std::optional<double> intensity;
  friend bool operator==(const AmbientOcclusionPatch&, const AmbientOcclusionPatch&) = default;
};

struct AmbientOcclusionParameter final {
  std::string_view property, label;
  double AmbientOcclusionSettings::* member;
  std::optional<double> AmbientOcclusionPatch::* patch;
  double minimum, maximum, neutral;
};
// Every numeric control is a per-pixel Field target (Directions too, see
// kAmbientOcclusionDirectionsProperty). Mask mode fades toward no occlusion.
inline constexpr std::array<AmbientOcclusionParameter, 4> kAmbientOcclusionParameters{{
    {"ambient_occlusion.depth", "Depth", &AmbientOcclusionSettings::depth, &AmbientOcclusionPatch::depth, 0, 100, 0},
    {"ambient_occlusion.distance", "Distance", &AmbientOcclusionSettings::distance,
     &AmbientOcclusionPatch::distance, .1, 10000, .1},
    {"ambient_occlusion.falloff", "Falloff", &AmbientOcclusionSettings::falloff, &AmbientOcclusionPatch::falloff,
     0, 1, 0},
    {"ambient_occlusion.intensity", "Intensity", &AmbientOcclusionSettings::intensity,
     &AmbientOcclusionPatch::intensity, 0, 4, 0},
}};
inline constexpr std::string_view kAmbientOcclusionDirectionsProperty = "ambient_occlusion.directions";
inline constexpr std::int32_t kAmbientOcclusionMinDirections = 4;
inline constexpr std::int32_t kAmbientOcclusionMaxDirections = 32;
// Interaction caps Directions here, like Slope Blur's Samples; preview and export
// use the authored count.
inline constexpr std::int32_t kAmbientOcclusionInteractiveDirections = 8;

void apply_ambient_occlusion_patch(AmbientOcclusionSettings&, const AmbientOcclusionPatch&);
[[nodiscard]] bool valid_ambient_occlusion_fx(const AmbientOcclusionSettings&) noexcept;
} // namespace vecto::core
