#pragma once
// Per-kind geometry of the constraint pass (docs/features/constraints.md, catalog):
// Aim angles, Distance positions, Limit clamps, and the curve frames that Path Follow
// and Attach place their owners on. Channels are ConstraintPose values in the tag's
// space; curves are artboard (world) space.
#include "vecto/core/eval_context.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/geometry/path_gradient.hpp"

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

namespace vecto::core {

// Where a curve puts its owner: a point and the tangent direction (degrees), world space.
struct ConstraintCurveFrame final {
  Point point{};
  double angle{};
  // Attach on bound artwork: the artwork's stretch there, in the frame's axes (along
  // and across `angle`); identity elsewhere. Follow Stretch applies it.
  AffineTransform stretch{};
};

// The evaluated world curves of target objects, built once per pass.
class ConstraintCurves final {
 public:
  ConstraintCurves(const EvalContext& eval, const Document& document) noexcept : eval_(eval), document_(document) {}
  // `object`'s evaluated output in artboard space as an arc-length table; null when it
  // has no curve. Call after the object's world is final.
  [[nodiscard]] const geometry::ArcLengthTable* table(const Uuid& object);

 private:
  const EvalContext& eval_;
  const Document& document_;
  std::unordered_map<Uuid, std::shared_ptr<const geometry::ArcLengthTable>> tables_;
};

// The owner rotation that turns `axis` from `from` toward `to`; none when they coincide.
// `mirrored` owners (negative determinant) have their Y axis on the other side.
[[nodiscard]] std::optional<double> aim_rotation(Point from, Point to, ConstraintAxis axis, bool mirrored) noexcept;
// The owner rotation that lays `axis` along a tangent angle.
[[nodiscard]] double axis_rotation(double tangent_degrees, ConstraintAxis axis, bool mirrored) noexcept;
// Distance: `owner` moved along the line from `target` to the kept or limited distance;
// none when they coincide.
[[nodiscard]] std::optional<Point> distance_position(Point owner, Point target, const ConstraintTagSettings&) noexcept;
// Limit: clamps the channels its mask selects. `reference` unwraps the rotation (the
// owner's authored winding), so limits beyond ±180° hold.
[[nodiscard]] ConstraintPose limit_pose(const ConstraintPose& from, const ConstraintTag&, double reference) noexcept;

// Path Follow: the frame at `progress` of the first contour's length; closed contours
// wrap, open ones clamp.
[[nodiscard]] std::optional<ConstraintCurveFrame> path_frame(const geometry::ArcLengthTable&, double progress) noexcept;
// Attach: the nearest point of any contour to `point`.
[[nodiscard]] std::optional<ConstraintCurveFrame> nearest_frame(const geometry::ArcLengthTable&, Point point) noexcept;
// Attach to a Point Selection tag of the path `object` (sampled anchors through `pose`,
// the bindings deforming it, and its world matrix): the members' centroid, oriented from
// the first member toward the second, or along the contour at a single member. Sets
// `problem` when the set is missing or empty.
[[nodiscard]] std::optional<ConstraintCurveFrame> selection_frame(const Document&, const Uuid& object,
                                                                  const Uuid& selection, const AffineTransform& world,
                                                                  const RigBindingPose& pose, std::string& problem);
// Attach pinned on bound artwork: the point `local` of a part (its own space, at rest)
// through `pose` and the part's `world` matrix, turned as the artwork turns there.
[[nodiscard]] ConstraintCurveFrame pinned_frame(const RigBindingPose& pose, Point local,
                                                const AffineTransform& world) noexcept;
// The owner channels a curve frame and target offsets give: the position offset lies in
// the frame (along, across) when aligned, else in world axes; the rotation follows the
// tangent plus the offset when aligned. Follow Stretch stretches the offset and scales
// the owner along its axes by the frame's stretch (times the scale offset).
[[nodiscard]] ConstraintPose curve_pose(const ConstraintPose& from, const ConstraintCurveFrame&,
                                        const ConstraintTarget&, const ConstraintTagSettings&) noexcept;
// The frame rotation a curve frame gives the owner before its offset.
[[nodiscard]] double curve_rotation(const ConstraintPose& from, const ConstraintCurveFrame&,
                                    const ConstraintTagSettings&) noexcept;

}  // namespace vecto::core
