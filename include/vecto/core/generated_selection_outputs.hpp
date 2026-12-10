#pragma once

#include "vecto/core/document_intents.hpp"

#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

struct GeneratedSelectionOutput final {
  std::string_view key;
  std::string_view name;
};

inline constexpr std::string_view kGeneratedOutputPrefix = "generate.output.";

template<class Settings>
inline auto* generated_selection_value(Settings& settings, std::string_view key) {
#define VECTO_SELECTION_OUTPUT(ID, LABEL) \
  if (key == "generated/" #ID || key == "generate.output." #ID) return &settings.ID;
#include "vecto/core/generated_selection_properties.inc"
#undef VECTO_SELECTION_OUTPUT
  return static_cast<decltype(&settings.result)>(nullptr);
}

inline std::string generated_selection_property(std::string_view key) {
  return std::string(kGeneratedOutputPrefix) + std::string(key.substr(10));
}

// Named parts a primitive kind publishes (primitive_parts.hpp), beside Result and the
// Outer/Inner Boundary every curve-producing object offers. Names are shared across
// kinds so one Input row can address equivalent parts.
inline std::span<const GeneratedSelectionOutput> primitive_part_outputs(PrimitiveKind kind) noexcept {
  static constexpr GeneratedSelectionOutput star[]{{"generated/tips", "Tips"}, {"generated/valleys", "Valleys"}};
  static constexpr GeneratedSelectionOutput polygon[]{{"generated/corners", "Corners"}};
  static constexpr GeneratedSelectionOutput rectangle[]{{"generated/corners", "Corners"},
      {"generated/top_edge", "Top Edge"}, {"generated/right_edge", "Right Edge"},
      {"generated/bottom_edge", "Bottom Edge"}, {"generated/left_edge", "Left Edge"}};
  static constexpr GeneratedSelectionOutput gear[]{{"generated/teeth", "Teeth"}, {"generated/roots", "Roots"}};
  static constexpr GeneratedSelectionOutput arrow[]{{"generated/tips", "Tips"}, {"generated/barbs", "Barbs"},
      {"generated/tail", "Tail"}};
  if (kind == PrimitiveKind::star) return star;
  if (kind == PrimitiveKind::polygon) return polygon;
  // A capsule is a rectangle with (fully) rounded corners.
  if (kind == PrimitiveKind::rectangle || kind == PrimitiveKind::capsule) return rectangle;
  if (kind == PrimitiveKind::gear) return gear;
  if (kind == PrimitiveKind::arrow) return arrow;
  return {};
}
inline constexpr GeneratedSelectionOutput kBoundaryOutputs[]{
    {"generated/outer_boundary", "Outer Boundary"}, {"generated/inner_boundary", "Inner Boundary"}};

// Modifiers with an Input tab: every deformer, and the Generate kinds that read
// it (docs/features/fields-effectors.md, Object Input).
// Generators of instances, points, images or their own content (Cloner, Packing,
// Halftone, Maze…) take no Input.
[[nodiscard]] constexpr bool generate_reads_input(GenerateModifierKind kind) noexcept {
  using K = GenerateModifierKind;
  switch (kind) {
    case K::rounding: case K::path_offset: case K::transform: case K::path_outline: case K::extrude:
    case K::resampler: case K::trim: case K::extend_curve: case K::symmetry: case K::subdivide:
    case K::segmentize: case K::weld: case K::bridge: case K::close_gaps: case K::triangulate:
    case K::delaunay: case K::flow_trails: case K::convex_hull: case K::connect_nearest:
    case K::grid_split: case K::sdf_blend: case K::vertex_bevel: case K::bezier_handles:
      return true;
    default:
      return false;
  }
}
// Kinds that select whole contours, where Contour Match applies: every reader but
// Rounding, which selects corners.
[[nodiscard]] constexpr bool generate_input_per_contour(GenerateModifierKind kind) noexcept {
  return generate_reads_input(kind) && kind != GenerateModifierKind::rounding;
}
// Contour readers that read a point set by its points instead: only member points
// (or segments between two members) take part; Contour Match applies to other sets.
[[nodiscard]] constexpr bool generate_input_reads_points(GenerateModifierKind kind) noexcept {
  using K = GenerateModifierKind;
  return kind == K::transform || kind == K::vertex_bevel || kind == K::bezier_handles || kind == K::weld || kind == K::subdivide ||
         kind == K::segmentize || kind == K::resampler || kind == K::extend_curve;
}

// Semantic slots exist independently of today's topology or enabled state.
inline std::vector<GeneratedSelectionOutput> generated_selection_outputs(GenerateModifierKind kind) {
  using K = GenerateModifierKind;
  std::vector<GeneratedSelectionOutput> result{{"generated/result", "Result"}};
  if (kind == K::path_outline) {
    result.insert(result.end(), {{"generated/original", "Original"},
        {"generated/band", "Band"}, {"generated/inner_boundary", "Inner Boundary"},
        {"generated/outer_boundary", "Outer Boundary"}, {"generated/contour", "Contour"}});
  } else if (kind == K::extrude) {
    result.insert(result.end(), {{"generated/original", "Original / Front"},
        {"generated/rear", "Rear"}, {"generated/sides", "Sides"}});
  } else if (kind == K::symmetry) {
    result.insert(result.end(), {{"generated/original", "Source Sector"},
                                {"generated/copies", "Copies"}});
  } else if (kind == K::extend_curve) {
    result.insert(result.end(), {{"generated/original", "Original Curve"},
        {"generated/start", "Start Extension"}, {"generated/end", "End Extension"}});
  } else if (kind == K::bridge || kind == K::close_gaps) {
    result.insert(result.end(), {{"generated/original", "Original Segments"},
                                {"generated/connections", "Connections"}});
  } else if (kind == K::rounding) {
    result.insert(result.end(), {{"generated/original", "Retained Segments"},
                                {"generated/corners", "Rounded Corners"}});
  } else if (kind == K::point_loom) {
    result.insert(result.end(), {{"generated/first_and_last", "First and Last"},
                                {"generated/all_points", "All Points"}});
  }
  if (generate_reads_input(kind)) result.push_back({"generated/unaffected", "Unaffected"});
  return result;
}

inline bool generated_selection_property_eligible(const GenerateModifierIntent& intent,
                                                 std::string_view property) {
  for (const auto& output : generated_selection_outputs(intent.kind))
    if (generated_selection_property(output.key) == property) return true;
  return false;
}

inline bool generated_selection_enabled(const GenerateModifierIntent& intent, std::string_view key) {
  const auto* value = generated_selection_value(intent.selection_outputs, key);
  return value && *value && std::ranges::any_of(generated_selection_outputs(intent.kind),
      [&](const auto& output) { return output.key == key; });
}

}  // namespace vecto::core
