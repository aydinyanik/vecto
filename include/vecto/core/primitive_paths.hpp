#pragma once
// Canonical paths generated from primitive and path intents, including Live Corners.
// Document queries (attachment and layout bounds, world matrices) use them as well as
// evaluation, so they do not need evaluator.hpp.
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <functional>
#include <optional>
#include <string>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

// Field layers read per point. Each output point uses the values read at its
// un-driven position: where it lies with these targets' authored values. Corners
// and samples of curves are points; Pattern Grid cells and Line Grid lines read
// their variation at their centers. Curves gain points where the values vary.
struct PrimitivePointFields final {
  struct Target final {
    PrimitiveFieldSlot slot;
    double authored{};
  };
  std::vector<Target> targets;          // primitive targets read per point
  std::vector<std::string> properties;  // every property read per point
  // A property's value at a primitive-local point, from its authored value.
  std::function<double(std::string_view property, double authored, Point at)> value;
  // The nested Hypocycloid level drawn, when its levels are separate items.
  std::optional<std::uint32_t> hypocycloid_level;
  // Smooth bends straight edges and adds curve points where the values vary; Fast
  // keeps corners only and curves at their base points (FieldPointDetail).
  bool smooth{true};
  [[nodiscard]] bool drives(std::string_view property) const noexcept;
  // Writes every target's value at `at` into `intent`.
  void apply(PrimitiveIntent& intent, Point at) const;
};
[[nodiscard]] CanonicalPath make_primitive_path(const PrimitiveIntent& primitive,
                                                const PrimitivePointFields* points = nullptr);
// A Rectangle whose Width, Height or Corner Radius is read at each corner.
[[nodiscard]] CanonicalPath make_point_field_rectangle_path(const PrimitiveIntent& rectangle,
                                                            const PrimitivePointFields& points);
[[nodiscard]] CanonicalPath make_editable_path(const PathIntent& path);

struct LiveCornerSelection final {
  std::vector<Uuid> anchors;
  double maximum_radius{};
  // Disengaged when selected radii cannot be represented by one requested
  // value (including independently clamped mixed-radius selections).
  std::optional<double> requested_radius;
  friend bool operator==(const LiveCornerSelection&,
                         const LiveCornerSelection&) = default;
};

// Component-space Live Corner analysis and editing. `shared_limit` applies the
// most constrained selected corner to the whole selection; when disabled each
// selected corner is clamped independently while preserving fixed neighboring
// live corners.
[[nodiscard]] std::optional<LiveCornerSelection> analyze_live_corners(
    const PathIntent& path, std::span<const Uuid> anchors,
    bool shared_limit = true);
[[nodiscard]] bool set_live_corner_radius(
    PathIntent& path, std::span<const Uuid> anchors, double radius,
    bool shared_limit = true);
[[nodiscard]] CanonicalPath evaluate_live_path_corners(const PathIntent& path);
// `radius_at`, when set, supplies each corner's radius from its anchor position and
// source element (Field-driven Rounding) instead of the uniform `radius`. Corners whose source
// element `held` reports stay sharp (a modifier's Input); the shared limit still
// counts them, so the selected corners round as they would without it.
[[nodiscard]] CanonicalPath round_all_path_corners(
    const CanonicalPath& path, double radius, bool shared_limit,
    const Uuid& selection_owner = {},
    const std::function<double(Point, std::size_t element)>& radius_at = {},
    const std::function<bool(std::size_t element)>& held = {});


struct PathSegmentLocation final {
  Uuid contour;
  Uuid segment;
  double parameter{};
  Point point{};
  double squared_distance{};
  friend bool operator==(const PathSegmentLocation&,
                         const PathSegmentLocation&) = default;
};

[[nodiscard]] std::optional<PathSegmentLocation> nearest_path_segment(
    const PathIntent& path, Point local_query) noexcept;
[[nodiscard]] PathIntent editable_path_from_canonical(
    const CanonicalPath& path, Uuid owner, std::string name,
    TransformIntent transform, std::optional<Uuid> parent,
    std::vector<Uuid> children);

}  // namespace vecto::core
