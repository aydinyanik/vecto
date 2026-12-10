#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct GraphAttributeTable;
struct GraphInstancePlacement final {
  std::string id;
  AffineTransform matrix; // Prototype-local to graph-owner-local placement.
};
// The values a Set Appearance node's wired value sockets gave one shape. Each replaces that
// value of the node's first fill or first stroke for this shape only; an empty one keeps the
// authored value.
struct GraphAppearanceValues final {
  std::optional<ColorValueIntent> fill_color, stroke_color;
  std::optional<double> fill_opacity, stroke_width;
  friend bool operator==(const GraphAppearanceValues&, const GraphAppearanceValues&) = default;
};
// Immutable owner-local canonical geometry. No authored objects or appearance.
struct GraphGeometry final {
  struct Member {
    std::shared_ptr<const CanonicalPath> path;
    AffineTransform local_matrix;
    std::uint32_t index{}, count{1};
    // Filled-region versus centerline semantics, independent of owner appearance.
    // A closed centerline is still not a native filled Boolean operand.
    bool filled_region{true};
    // Point populations and curve anchors share the same iteration domain. The
    // optional attributes parallel point-only path elements, in member-local space.
    std::shared_ptr<const std::vector<PointCloudPoint>> point_attributes{};
    std::string point_namespace{};
    std::shared_ptr<const GraphAttributeTable> attributes{};
    std::shared_ptr<const std::vector<std::string>> point_ids{};
    std::shared_ptr<const GraphInstancePlacement> instance{};
    // The Set Appearance nodes of the owner's graphs whose fills and whose strokes this member
    // is drawn with; empty draws that half with the owner's. A reference beside the path: never
    // colour values and never part of the path.
    Uuid fill_appearance{}, stroke_appearance{};
    // Per-shape values of those looks (the fill values belong to `fill_appearance`, the stroke
    // values to `stroke_appearance`). Published beside the path, so a changed colour or width
    // builds no path.
    std::shared_ptr<const GraphAppearanceValues> appearance_values{};
    // A Maze's solved route in member-local space, read by a Maze Solution node.
    std::shared_ptr<const CanonicalPath> maze_solution{};
  };
  std::vector<Member> members;
};
}
