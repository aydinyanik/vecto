#pragma once
// A 3D Spline off its plane as a Path Field source (docs/features/splines-3d.md section 8).
// A 3D reader measures the distance to the curve point by point in 3D. The curve has no
// inside, so Closed does not apply: it reads as a capsule, or as a ring when the spline is
// closed. A flat 3D Spline and every planar reader keep the 2D reference of the flattened curve.
//
// Coordinates are the Path Field's 3D frame (SpatialPathFrame): Field-local XY on the curve's
// plane, with the height off that plane as Z, in Field-local units.

#include "vecto/core/document.hpp"
#include "vecto/core/spatial.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {

struct FieldIntent;

// The frame point a 3D reader samples at world `point`.
[[nodiscard]] SpatialPoint path_field_point(const SpatialPathFrame&, SpatialPoint point) noexcept;

class PathFieldSpline3D final {
 public:
  // The search over curve `path`, or null unless it is a 3D Spline with a point or handle off
  // its plane.
  [[nodiscard]] static std::shared_ptr<const PathFieldSpline3D> prepare(
      const Document&, const Uuid& path, const SpatialPathFrame&);

  // Influence at frame `point` within `radius`, shaped by the Field's Start, End, Offset and
  // Along remap as the 2D reading is. Nullopt where the curve contributes nothing.
  [[nodiscard]] std::optional<double> value(const FieldIntent&, double radius, SpatialPoint point) const noexcept;

  [[nodiscard]] double total_length() const noexcept { return total_length_; }

 private:
  // One straight piece of the sampled curve and where it starts along the whole curve.
  struct Segment final {
    SpatialPoint start;
    SpatialPoint end;
    double start_length{};
    double length{};
  };
  // The bounds of a run of consecutive segments.
  struct Box final {
    SpatialPoint low;
    SpatialPoint high;
    std::size_t first{};
    std::size_t count{};
  };
  struct Nearest final {
    double distance_squared{};
    double length{};
  };

  // The nearest curve point with an arc length in [low, high], exact within `limit`.
  [[nodiscard]] std::optional<Nearest> nearest(SpatialPoint point, double limit, double low, double high) const noexcept;
  void build_boxes();

  std::vector<Segment> segments_;
  std::vector<Box> boxes_;
  double total_length_{};
};

}  // namespace vecto::core
