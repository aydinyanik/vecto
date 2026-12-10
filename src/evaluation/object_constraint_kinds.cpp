#include "object_constraint_kinds.hpp"

#include "curve_reference.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto_runtime_rig/rig_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kDegrees = 180.0 / std::numbers::pi;
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kEpsilon = 1e-9;

Point cubic_point(const std::array<Point, 4>& c, double t) noexcept {
  const double u = 1 - t, a = u * u * u, b = 3 * u * u * t, d = 3 * u * t * t, e = t * t * t;
  return {a * c[0].x + b * c[1].x + d * c[2].x + e * c[3].x, a * c[0].y + b * c[1].y + d * c[2].y + e * c[3].y};
}
double squared(Point a, Point b) noexcept { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }
double angle_of(Point direction) noexcept { return std::atan2(direction.y, direction.x) * kDegrees; }
// GAME-020: Aim, Distance and Limit are runtime/rig functions, shared with the game runtime.
namespace rig = vecto_runtime::rig;
rig::Vec2 vec(Point p) noexcept { return {p.x, p.y}; }
Point point_of(rig::Vec2 v) noexcept { return {v.x, v.y}; }
rig::Axis axis_of(ConstraintAxis axis) noexcept {
  switch (axis) {
    case ConstraintAxis::x_negative: return rig::Axis::x_negative;
    case ConstraintAxis::y_positive: return rig::Axis::y_positive;
    case ConstraintAxis::y_negative: return rig::Axis::y_negative;
    default: return rig::Axis::x_positive;
  }
}
}  // namespace

const geometry::ArcLengthTable* ConstraintCurves::table(const Uuid& object) {
  if (const auto found = tables_.find(object); found != tables_.end()) return found->second.get();
  std::shared_ptr<const geometry::ArcLengthTable> table;
  if (const auto path = evaluated_curve_reference(eval_, document_, object, {}, EvaluationQuality::final)) {
    auto built = std::make_shared<geometry::ArcLengthTable>(geometry::build_arc_length_table(*path, EvaluationQuality::final));
    if (!built->contours.empty()) table = std::move(built);
  }
  return tables_.emplace(object, std::move(table)).first->second.get();
}

std::optional<double> aim_rotation(Point from, Point to, ConstraintAxis axis, bool mirrored) noexcept {
  return rig::aim_rotation(vec(from), vec(to), axis_of(axis), mirrored);
}

double axis_rotation(double tangent_degrees, ConstraintAxis axis, bool mirrored) noexcept {
  return rig::axis_rotation(tangent_degrees, axis_of(axis), mirrored);
}

std::optional<Point> distance_position(Point owner, Point target, const ConstraintTagSettings& settings) noexcept {
  const auto placed = rig::distance_position(vec(owner), vec(target), settings.distance_mode == ConstraintDistanceMode::keep,
                                             settings.distance, settings.distance_min, settings.distance_max);
  if (!placed) return std::nullopt;
  return point_of(*placed);
}

ConstraintPose limit_pose(const ConstraintPose& from, const ConstraintTag& tag, double reference) noexcept {
  const auto& s = tag.settings;
  const auto& mask = tag.channels;
  const rig::LimitRanges ranges{s.position_x_min, s.position_x_max, s.position_y_min, s.position_y_max, s.rotation_min,
                                s.rotation_max,   s.scale_x_min,    s.scale_x_max,    s.scale_y_min,    s.scale_y_max};
  const auto to = rig::limit_pose({vec(from.position), from.rotation, vec(from.scale)},
                                  {mask.position_x, mask.position_y, mask.rotation, mask.scale_x, mask.scale_y}, ranges,
                                  reference);
  return {point_of(to.position), to.rotation, point_of(to.scale)};
}

std::optional<ConstraintCurveFrame> path_frame(const geometry::ArcLengthTable& table, double progress) noexcept {
  if (table.contours.empty()) return std::nullopt;
  const auto& contour = table.contours.front();
  if (contour.length <= kEpsilon) return std::nullopt;
  const double wrapped = contour.closed ? progress - std::floor(progress) : std::clamp(progress, 0.0, 1.0);
  const auto coordinate = geometry::path_coordinate_at(table, 0, wrapped);
  if (coordinate.degenerate) return std::nullopt;
  return ConstraintCurveFrame{coordinate.point, angle_of(geometry::path_tangent_at(table, coordinate))};
}

std::optional<ConstraintCurveFrame> nearest_frame(const geometry::ArcLengthTable& table, Point point) noexcept {
  double best = std::numeric_limits<double>::infinity();
  std::size_t best_contour{}, best_segment{};
  double best_t{};
  const std::array<Point, 4>* best_cubic{};
  for (std::size_t c = 0; c < table.contours.size(); ++c)
    for (std::size_t s = 0; s < table.contours[c].segments.size(); ++s) {
      const auto& segment = table.contours[c].segments[s];
      if (segment.length <= kEpsilon) continue;
      // Coarse samples over each accepted leaf, then a bracketed refinement.
      const auto refine = [&](double t0, double t1) {
        constexpr int kSamples = 8;
        double local_best = std::numeric_limits<double>::infinity(), local_t = t0;
        for (int i = 0; i <= kSamples; ++i) {
          const double t = t0 + (t1 - t0) * i / kSamples;
          const double d = squared(cubic_point(segment.cubic, t), point);
          if (d < local_best) { local_best = d; local_t = t; }
        }
        double step = (t1 - t0) / kSamples;
        for (int iteration = 0; iteration < 24 && step > 1e-12; ++iteration) {
          step *= 0.5;
          for (const double t : {local_t - step, local_t + step}) {
            const double clamped = std::clamp(t, t0, t1);
            const double d = squared(cubic_point(segment.cubic, clamped), point);
            if (d < local_best) { local_best = d; local_t = clamped; }
          }
        }
        if (local_best < best) {
          best = local_best;
          best_contour = c;
          best_segment = s;
          best_t = local_t;
          best_cubic = &segment.cubic;
        }
      };
      if (segment.leaves.empty()) refine(0, 1);
      for (const auto& leaf : segment.leaves) refine(leaf.t0, leaf.t1);
    }
  if (!best_cubic) return std::nullopt;
  geometry::PathCoordinate coordinate;
  coordinate.contour = best_contour;
  coordinate.segment = best_segment;
  coordinate.parameter = best_t;
  return ConstraintCurveFrame{cubic_point(*best_cubic, best_t), angle_of(geometry::path_tangent_at(table, coordinate))};
}

namespace {
// The frame of a deformation with world-space linear part `j` at `point`: the angle
// the x direction turns to (or `angle`), and the stretch left in that frame's axes.
ConstraintCurveFrame surface_frame(Point point, const AffineTransform& j, std::optional<double> angle = std::nullopt) noexcept {
  const double turned = angle.value_or(std::atan2(j.b, j.a) * kDegrees);
  const double c = std::cos(turned * kRadians), s = std::sin(turned * kRadians);
  // R(-angle) * j
  return {point, turned, {c * j.a + s * j.b, -s * j.a + c * j.b, c * j.c + s * j.d, -s * j.c + c * j.d, 0, 0}};
}

// The world-space linear part of `pose` at `local` of a node with matrix `world`.
AffineTransform world_jacobian(const RigBindingPose& pose, Point local, const AffineTransform& world) noexcept {
  auto j = compose(world, pose.linear_at(local));
  if (const auto back = inverse(world)) j = compose(j, *back);
  j.tx = j.ty = 0;
  return j;
}
}  // namespace

ConstraintCurveFrame pinned_frame(const RigBindingPose& pose, Point local, const AffineTransform& world) noexcept {
  return surface_frame(transform_point(world, pose.map(local)), world_jacobian(pose, local, world));
}

std::optional<ConstraintCurveFrame> selection_frame(const Document& document, const Uuid& object, const Uuid& selection,
                                                    const AffineTransform& world, const RigBindingPose& pose,
                                                    std::string& problem) {
  const auto* path = document.find_path(object);
  if (!path) {
    problem = "Point Selections need a Path target";
    return std::nullopt;
  }
  const auto tag = std::ranges::find(path->point_selection_tags, selection, &PointSelectionTag::id);
  if (tag == path->point_selection_tags.end()) {
    problem = "The Point Selection no longer exists; pick another one";
    return std::nullopt;
  }
  // Members in path order: the first two give the orientation. Bound paths place
  // their anchors through the bindings, as drawn.
  const auto placed = [&](Point p) { return transform_point(world, pose.map(p)); };
  std::vector<Point> points;
  Point single_direction{1, 0}, rest{};
  for (const auto& contour : path->contours)
    for (std::size_t i = 0; i < contour.anchors.size(); ++i) {
      if (!tag->contains(contour.anchors[i].id)) continue;
      points.push_back(placed(contour.anchors[i].position));
      rest.x += contour.anchors[i].position.x;
      rest.y += contour.anchors[i].position.y;
      if (points.size() == 1 && contour.anchors.size() > 1) {
        const bool last = i + 1 == contour.anchors.size() && !contour.closed;
        const auto& a = contour.anchors[last ? i - 1 : i];
        const auto& b = contour.anchors[last ? i : (i + 1) % contour.anchors.size()];
        const auto pa = placed(a.position), pb = placed(b.position);
        single_direction = {pb.x - pa.x, pb.y - pa.y};
      }
    }
  if (points.empty()) {
    problem = "The Point Selection is empty";
    return std::nullopt;
  }
  Point centroid{};
  for (const auto& p : points) {
    centroid.x += p.x / double(points.size());
    centroid.y += p.y / double(points.size());
  }
  const Point direction = points.size() > 1 ? Point{points[1].x - points[0].x, points[1].y - points[0].y} : single_direction;
  const double angle = std::hypot(direction.x, direction.y) > kEpsilon ? angle_of(direction) : 0.0;
  if (pose.empty()) return ConstraintCurveFrame{centroid, angle};
  // The stretch at the members' rest centroid.
  const Point middle{rest.x / double(points.size()), rest.y / double(points.size())};
  return surface_frame(centroid, world_jacobian(pose, middle, world), angle);
}

double curve_rotation(const ConstraintPose& from, const ConstraintCurveFrame& frame,
                      const ConstraintTagSettings& settings) noexcept {
  return settings.align ? axis_rotation(frame.angle, settings.axis, from.scale.y < 0) : from.rotation;
}

ConstraintPose curve_pose(const ConstraintPose& from, const ConstraintCurveFrame& frame, const ConstraintTarget& target,
                          const ConstraintTagSettings& settings) noexcept {
  auto to = from;
  const bool stretch = settings.follow_stretch;
  const auto& m = frame.stretch;
  const auto stretched = [&](Point p) { return stretch ? Point{m.a * p.x + m.c * p.y, m.b * p.x + m.d * p.y} : p; };
  const double c = std::cos(frame.angle * kRadians), s = std::sin(frame.angle * kRadians);
  const auto turned = [&](Point p, double sign) { return Point{c * p.x - sign * s * p.y, sign * s * p.x + c * p.y}; };
  const auto& offset = target.offset_position;
  if (settings.align) {
    const auto along = turned(stretched(offset), 1);
    to.position = {frame.point.x + along.x, frame.point.y + along.y};
    to.rotation = curve_rotation(from, frame, settings) + target.offset_rotation;
  } else {
    // World-axis offsets stretch in world axes.
    const auto moved = stretch ? turned(stretched(turned(offset, -1)), 1) : offset;
    to.position = {frame.point.x + moved.x, frame.point.y + moved.y};
  }
  if (stretch) {
    // The owner's axes in the frame's axes.
    const double a = (to.rotation - frame.angle) * kRadians;
    to.scale.x *= std::hypot(m.a * std::cos(a) + m.c * std::sin(a), m.b * std::cos(a) + m.d * std::sin(a)) *
                  target.offset_scale.x;
    to.scale.y *= std::hypot(-m.a * std::sin(a) + m.c * std::cos(a), -m.b * std::sin(a) + m.d * std::cos(a)) *
                  target.offset_scale.y;
  }
  return to;
}

}  // namespace vecto::core
