#pragma once
#include "vecto/core/noise.hpp"
#include "vecto/core/normal_map.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Distance (FX > Texture) turns the input into a gray ramp measuring the distance
// from its edge (docs/features/texture-maps.md section 5). The edge is where the
// Source Channel crosses Threshold. Inside rises from 0 at the edge to 1 at
// Distance inside the shape, Outside the same outside it, and Both is signed:
// 0.5 at the edge, 1 at Distance inside and 0 at Distance outside. Falloff maps
// the normalized distance; Bands quantizes the result into even hard steps.
// The output is opaque grayscale over the stage frame.
enum class DistanceSide : std::uint8_t { outside, inside, both };

template <class T> inline constexpr auto distance_fx_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto distance_fx_enum_names<DistanceSide> =
    std::array<std::string_view, 3>{"outside", "inside", "both"};
inline constexpr std::array<std::string_view, 3> kDistanceSideLabels{"Outside", "Inside", "Both"};

template <class T> constexpr std::string_view distance_fx_enum_name(T value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < distance_fx_enum_names<T>.size() ? distance_fx_enum_names<T>[index] : std::string_view{};
}
template <class T> constexpr std::optional<T> parse_distance_fx_enum(std::string_view text) noexcept {
  for (std::size_t i = 0; i < distance_fx_enum_names<T>.size(); ++i)
    if (distance_fx_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

inline constexpr std::int32_t kDistanceMaxBands = 64;

struct DistanceSettings final {
  NormalMapSource source{NormalMapSource::alpha};
  double threshold{0.5};
  DistanceSide side{DistanceSide::inside};
  double distance{16.0};  // Owner-local units.
  std::int32_t bands{};   // Zero is a smooth ramp.
  std::vector<SplineProfilePoint> falloff;
  friend bool operator==(const DistanceSettings&, const DistanceSettings&) = default;
};

struct DistancePatch final {
  std::optional<NormalMapSource> source;
  std::optional<double> threshold;
  std::optional<DistanceSide> side;
  std::optional<double> distance;
  std::optional<std::int32_t> bands;
  friend bool operator==(const DistancePatch&, const DistancePatch&) = default;
};

struct DistanceParameter final {
  std::string_view property, label;
  double DistanceSettings::* member;
  std::optional<double> DistancePatch::* patch;
  double minimum, maximum, neutral;
};
// Threshold and Distance are per-pixel Field targets (Bands too, see
// kDistanceBandsProperty). Mask mode fades Threshold to 0.5 and Distance to its
// smallest value.
inline constexpr std::array<DistanceParameter, 2> kDistanceParameters{{
    {"distance.threshold", "Threshold", &DistanceSettings::threshold, &DistancePatch::threshold, 0, 1, .5},
    {"distance.distance", "Distance", &DistanceSettings::distance, &DistancePatch::distance, .1, 10000, .1},
}};
inline constexpr std::string_view kDistanceBandsProperty = "distance.bands";

void apply_distance_patch(DistanceSettings&, const DistancePatch&);
[[nodiscard]] bool valid_distance(const DistanceSettings&) noexcept;
// Linear: the normalized distance passes through unchanged.
[[nodiscard]] std::vector<SplineProfilePoint> default_distance_falloff();
[[nodiscard]] std::string distance_falloff_field(const Uuid& point, std::string_view field);

struct DistanceFalloffProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const DistanceFalloffProperties&, const DistanceFalloffProperties&) = default;
};
} // namespace vecto::core
