#pragma once
#include "vecto/core/noise.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace vecto::core {
enum class MorphologyNeighborhood {
  square, circle, octagon, dodecagon, diamond, hexagon, cross, diagonal_cross, asterisk, horizontal, vertical
};
inline constexpr std::array<std::string_view, 11> morphology_neighborhood_names{
    "square", "circle", "octagon", "dodecagon", "diamond", "hexagon", "cross", "diagonal_cross", "asterisk",
    "horizontal", "vertical"};
constexpr std::string_view morphology_neighborhood_name(MorphologyNeighborhood value) {
  const auto index = static_cast<std::size_t>(value);
  return index < morphology_neighborhood_names.size() ? morphology_neighborhood_names[index] : "";
}
constexpr std::optional<MorphologyNeighborhood> parse_morphology_neighborhood(std::string_view value) {
  for (std::size_t i = 0; i < morphology_neighborhood_names.size(); ++i)
    if (morphology_neighborhood_names[i] == value) return static_cast<MorphologyNeighborhood>(i);
  return {};
}
enum class MorphologyEdgeQuality { crisp, smooth };
inline constexpr std::array<std::string_view, 2> morphology_edge_quality_names{"crisp", "smooth"};
constexpr std::string_view morphology_edge_quality_name(MorphologyEdgeQuality value) {
  const auto index = static_cast<std::size_t>(value);
  return index < morphology_edge_quality_names.size() ? morphology_edge_quality_names[index] : "";
}
constexpr std::optional<MorphologyEdgeQuality> parse_morphology_edge_quality(std::string_view value) {
  for (std::size_t i = 0; i < morphology_edge_quality_names.size(); ++i)
    if (morphology_edge_quality_names[i] == value) return static_cast<MorphologyEdgeQuality>(i);
  return {};
}
// Footprint rotation symmetry in degrees, and the footprint's farthest reach as a
// multiple of Distance once rotated. Circle has no orientation (period 0).
constexpr double morphology_neighborhood_period(MorphologyNeighborhood value) {
  switch (value) {
    case MorphologyNeighborhood::circle: return 0;
    case MorphologyNeighborhood::dodecagon: return 30;
    case MorphologyNeighborhood::octagon: case MorphologyNeighborhood::asterisk: return 45;
    case MorphologyNeighborhood::hexagon: return 60;
    case MorphologyNeighborhood::horizontal: case MorphologyNeighborhood::vertical: return 180;
    default: return 90;
  }
}
constexpr double morphology_neighborhood_reach(MorphologyNeighborhood value) {
  switch (value) {
    case MorphologyNeighborhood::square: case MorphologyNeighborhood::diagonal_cross: return 1.4142135623730951;
    case MorphologyNeighborhood::octagon: return 1.0823922002923940;  // sqrt(4-2*sqrt(2))
    case MorphologyNeighborhood::dodecagon: return 1.0352761804100830;  // 1/cos(15 degrees)
    default: return 1;
  }
}
// A nonzero Aspect squashes one footprint axis, leaving only half-turn symmetry.
constexpr double morphology_footprint_period(MorphologyNeighborhood value, bool aspect) {
  return aspect ? 180 : morphology_neighborhood_period(value);
}
// Signed owner-local distance, with a selectable neighborhood that Angle rotates in
// owner-local degrees (positive turns +x toward +y, like other FX angles). Aspect
// (percent) scales the footprint's local y (positive) or x (negative) axis by
// 1-|Aspect|/100 before Angle, so Distance stays the longest reach. Alpha Only
// retains source chroma; Smooth interpolates adjacent integer-pixel footprints and
// adjacent footprint angles. The light controls shape dilation only: Highlight
// Threshold/Knee (percent of white, linear luminance) select which pixels spread and
// Falloff (percent) mixes each spread footprint
// toward its Falloff Profile; Fringe (percent) scales the red/blue spread radii in opposite
// directions (Alpha Only off).
struct MorphologySettings final {
#define MORPHOLOGY_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "morphology_fields.inc"
#undef MORPHOLOGY_FIELD
  // Falloff Profile: spread brightness (0-1) from the footprint center (0) to its
  // edge (1). Empty reads as the linear default, full light at the center.
  std::vector<SplineProfilePoint> profile;
  friend bool operator==(const MorphologySettings&, const MorphologySettings&) = default;
};
// Linear from full light at the center to none at the edge.
[[nodiscard]] std::vector<SplineProfilePoint> default_morphology_profile();
// The animation field of one Falloff Profile point coordinate.
[[nodiscard]] std::string morphology_profile_field(const Uuid& point, std::string_view field);
struct MorphologyProfileProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const MorphologyProfileProperties&, const MorphologyProfileProperties&) = default;
};
struct MorphologyPatch final {
#define MORPHOLOGY_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "morphology_fields.inc"
#undef MORPHOLOGY_FIELD
  friend bool operator==(const MorphologyPatch&, const MorphologyPatch&) = default;
};
inline void apply_morphology_patch(MorphologySettings& value, const MorphologyPatch& patch) {
#define MORPHOLOGY_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "morphology_fields.inc"
#undef MORPHOLOGY_FIELD
}
inline bool valid_morphology(const MorphologySettings& value) {
  return std::isfinite(value.distance) && value.distance >= -10000 && value.distance <= 10000 &&
      std::isfinite(value.angle) && value.angle >= -3600 && value.angle <= 3600 &&
      std::isfinite(value.aspect) && value.aspect >= -100 && value.aspect <= 100 &&
      std::isfinite(value.brightness_response) && value.brightness_response >= -100 && value.brightness_response <= 100 &&
      std::isfinite(value.highlight_threshold) && value.highlight_threshold >= 0 && value.highlight_threshold <= 1000 &&
      std::isfinite(value.highlight_knee) && value.highlight_knee >= 0 && value.highlight_knee <= 100 &&
      std::isfinite(value.falloff) && value.falloff >= 0 && value.falloff <= 100 &&
      std::isfinite(value.fringe) && value.fringe >= -50 && value.fringe <= 50 &&
      !morphology_edge_quality_name(value.edge_quality).empty() &&
      !morphology_neighborhood_name(value.neighborhood).empty();
}
} // namespace vecto::core
