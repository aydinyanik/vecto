#pragma once

#include <optional>
#include <string_view>

namespace vecto::core {

// Authored publication switches. Semantic membership remains evaluated data.
struct GeneratedSelectionOutputs final {
#define VECTO_SELECTION_OUTPUT(ID, LABEL) bool ID{};
#include "vecto/core/generated_selection_properties.inc"
#undef VECTO_SELECTION_OUTPUT
  friend bool operator==(const GeneratedSelectionOutputs&, const GeneratedSelectionOutputs&) = default;
};

enum class GeometryOutput { curves, points_only };
inline constexpr std::string_view kGeometryOutput = "output.geometry";

inline std::string_view geometry_output_name(GeometryOutput output) noexcept {
  return output == GeometryOutput::points_only ? "points-only" : "curves";
}

inline std::optional<GeometryOutput> parse_geometry_output(std::string_view value) noexcept {
  if (value == "curves") return GeometryOutput::curves;
  if (value == "points-only") return GeometryOutput::points_only;
  return std::nullopt;
}

}  // namespace vecto::core
