#pragma once
// 3D Spline helpers (docs/features/splines-3d.md): local Z of a point, flatness,
// the point-editing curve lookup and the curve sampled as 3D polylines.
// Coordinates are the spline's local space: X right, Y down, Z away from the
// default front camera. Placement belongs to TransformIntent.

#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/spatial.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {

// Z channels of a 3D Spline point. They sit beside the path point X and Y fields
// (path_point_animation.hpp) under the same address, "path.point.<anchor>.<field>",
// so a converted Path keeps its point tracks. Handle Z is relative to the anchor.
inline constexpr std::array<std::string_view, 3> kSpline3DPointAnimationFields{
    "position.z", "incoming.z", "outgoing.z"};

// A valid curve whose depth records are finite, non-zero, unique, name existing
// anchors and follow contour order.
[[nodiscard]] bool valid_spline_3d(const Spline3DIntent&) noexcept;

// Local Z of `anchor`; zeros when it has no record.
[[nodiscard]] Spline3DAnchorDepth spline_3d_depth(const Spline3DIntent&, const Uuid& anchor) noexcept;

// Stores `value` for its anchor, keeping the depth list normalized.
void set_spline_3d_depth(Spline3DIntent&, const Spline3DAnchorDepth& value);

// Drops records of missing anchors and all-zero records, and orders the rest by contour position.
void normalize_spline_3d_depth(Spline3DIntent&);

// True when every point and handle lies in the local Z = 0 plane.
[[nodiscard]] bool spline_3d_flat(const Spline3DIntent&) noexcept;

// The base value of a point channel: X, Y and corner radius from the flattened
// curve, Z from the depth records. Nullopt for an unknown anchor or field.
[[nodiscard]] std::optional<double> spline_3d_point_animation_base(
    const Spline3DIntent&, std::string_view property) noexcept;

// The curve that point editing reads for object `id`: a Path, or a 3D Spline's
// flattened curve. 2D-only consumers keep using Document::find_path.
[[nodiscard]] const PathIntent* find_curve(const Document&, const Uuid& id) noexcept;
[[nodiscard]] PathIntent* mutable_curve(Document&, const Uuid& id);

// An anchor and the ends of its two handles in local 3D. A collapsed handle ends on the anchor.
struct Spline3DAnchorPoints final {
  SpatialPoint position;
  SpatialPoint incoming;
  SpatialPoint outgoing;
};
[[nodiscard]] Spline3DAnchorPoints spline_3d_anchor_points(
    const Spline3DIntent&, const PathAnchorIntent&) noexcept;

// One contour sampled in local 3D. A segment without handles is one straight step;
// a curved segment takes `steps` samples. Live Corner rounding is not applied.
struct Spline3DPolyline final {
  Uuid contour;
  std::vector<SpatialPoint> points;
  bool closed{};
};
[[nodiscard]] std::vector<Spline3DPolyline> spline_3d_polylines(
    const Spline3DIntent&, std::size_t steps = 24);

// The same contours for readers that measure the curve (Path Field, Follow Path, Shape
// emission): a curved segment takes as many samples as keep it within `tolerance` local units.
[[nodiscard]] std::vector<Spline3DPolyline> spline_3d_polylines_within(
    const Spline3DIntent&, double tolerance);

}  // namespace vecto::core
