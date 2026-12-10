#pragma once
// Path Field curve data (docs/features/fields-effectors.md, Path Field outputs): what a Path
// Field reads from the nearest point of its curve. Influence is the original proximity signal;
// every other Output keeps its own units and sign, and distance only sets how strongly the
// value contributes (full inside Inner Radius, fading to nothing at Radius).
#include "vecto/core/object_field_settings.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace vecto::core {

enum class PathFieldOutput : std::uint8_t {
  influence, distance, signed_side, signed_region, progress, arc_length,
  tangent, normal, toward_direction, toward_vector, nearest_position
};
template <> inline constexpr auto object_field_names<PathFieldOutput> = std::array<std::string_view, 11>{
    "influence", "distance", "signed_side", "signed_region", "progress", "arc_length",
    "tangent", "normal", "toward_direction", "toward_vector", "nearest_position"};

inline constexpr std::string_view kFieldPathOutput = "field.path_data.output";
inline constexpr std::string_view kFieldPathComponent = "field.path_data.component";
inline constexpr std::string_view kFieldPathInputLow = "field.path_data.input_low";
inline constexpr std::string_view kFieldPathInputHigh = "field.path_data.input_high";

// Vector2 outputs offer every Component; scalar ones read their single value.
[[nodiscard]] constexpr bool path_field_vector(PathFieldOutput value) noexcept {
  return value >= PathFieldOutput::tangent;
}
// The input range that suits an output's typical values at the default Radius. It is applied
// when Output or Component changes while Input Min/Max still hold the previous suggestion.
[[nodiscard]] constexpr ObjectFieldRange path_field_suggested_range(PathFieldOutput output,
    ObjectFieldComponent component) noexcept {
  using O = PathFieldOutput;
  using C = ObjectFieldComponent;
  if (path_field_vector(output) && component == C::angle) return {-180, 180};
  switch (output) {
    case O::influence: case O::progress: return {0, 1};
    case O::distance: return {0, 50};
    case O::signed_side: case O::signed_region: return {-50, 50};
    case O::arc_length: return {0, 1000};
    case O::tangent: case O::normal: case O::toward_direction:
      return component == C::length ? ObjectFieldRange{0, 1} : ObjectFieldRange{-1, 1};
    case O::toward_vector:
      return component == C::length ? ObjectFieldRange{0, 50} : ObjectFieldRange{-50, 50};
    case O::nearest_position: return {-1000, 1000};
  }
  return {0, 1};
}

struct PathFieldData final {
  PathFieldOutput output{PathFieldOutput::influence};
  ObjectFieldComponent component{ObjectFieldComponent::whole};
  // Local reads vectors and positions in the consumer's own frame (for FX, the raster the
  // value is applied in); World reads them in document-world axes. Distances, Radius and
  // arc length are always world units so a nonuniform scale cannot skew them.
  ObjectFieldSpace space{ObjectFieldSpace::local};
  double inner_radius{};
  double input_low{};
  double input_high{1.0};
  friend bool operator==(const PathFieldData&, const PathFieldData&) = default;
};

// Contribution at `distance` from the curve: 1 inside Inner Radius, 0 at Radius, linear
// between. An Inner Radius at or past Radius gives a hard edge at Radius.
[[nodiscard]] inline double path_field_weight(double distance, double inner, double radius) noexcept {
  if (!(distance <= radius)) return 0.0;
  if (distance <= inner || inner >= radius) return 1.0;
  return (radius - distance) / (radius - inner);
}

[[nodiscard]] inline bool valid_path_field_data(const PathFieldData& value) noexcept {
#define VECTO_PATH_DATA_NUMBER(P, M, LABEL, LOW, HIGH, STEP) \
  if (!std::isfinite(value.M) || value.M < LOW || value.M > HIGH) return false;
#define VECTO_PATH_DATA_CHOICE(P, M, LABEL, TYPE) if (object_field_name(value.M).empty()) return false;
#include "vecto/core/path_field_properties.inc"
#undef VECTO_PATH_DATA_NUMBER
#undef VECTO_PATH_DATA_CHOICE
  return true;
}

}  // namespace vecto::core
