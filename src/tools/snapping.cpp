#include "vecto/core/snapping.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {

using geometry::point_math::add;
using geometry::point_math::sub;
using geometry::point_math::mul;
using geometry::point_math::dot;
using geometry::point_math::length;
using geometry::point_math::cubic_point;
using geometry::point_math::cubic_derivative;
using geometry::point_math::cubic_second_derivative;
Point normalize(Point value) noexcept {
  const double size = length(value);
  return size > 1.0e-14 ? mul(value, 1.0 / size) : Point{};
}
double distance(Point a, Point b) noexcept { return length(sub(a, b)); }

bool excluded(const std::vector<Uuid>& values, const Uuid& value) noexcept {
  return std::ranges::find(values, value) != values.end();
}

int class_priority(SnapClass kind) noexcept {
  switch (kind) {
    case SnapClass::guide:
    case SnapClass::guide_intersection:
    case SnapClass::layout_guide:
    case SnapClass::layout_guide_intersection: return 0;
    case SnapClass::curve_anchor:
    case SnapClass::joint: return 1;
    case SnapClass::curve_midpoint: return 2;
    case SnapClass::tangent: return 3;
    case SnapClass::curve_extremum:
    case SnapClass::curve_nearest:
    case SnapClass::bone: return 4;
    case SnapClass::object_center: return 5;
    case SnapClass::object_bound: return 6;
    case SnapClass::equal_spacing:
    case SnapClass::padding: return 7;
    case SnapClass::text_baseline: return 8;
    case SnapClass::artboard: return 9;
    case SnapClass::grid: return 10;
    case SnapClass::orthogonal_constraint:
    case SnapClass::angle_constraint: return 10;
  }
  return 11;
}

bool class_enabled(SnapClass kind, std::uint32_t enabled) noexcept {
  switch (kind) {
    case SnapClass::guide:
    case SnapClass::guide_intersection: return (enabled & snap_guides) != 0;
    case SnapClass::layout_guide:
    case SnapClass::layout_guide_intersection: return (enabled & snap_layout_guides) != 0;
    case SnapClass::curve_anchor:
      return (enabled & (snap_points | snap_curves)) != 0;
    case SnapClass::curve_midpoint: return (enabled & snap_curve_midpoints) != 0;
    case SnapClass::curve_extremum:
    case SnapClass::curve_nearest: return (enabled & snap_curves) != 0;
    case SnapClass::tangent: return (enabled & snap_tangents) != 0;
    case SnapClass::object_center: return (enabled & snap_object_centers) != 0;
    case SnapClass::object_bound: return (enabled & snap_object_bounds) != 0;
    case SnapClass::equal_spacing: return (enabled & snap_equal_spacing) != 0;
    case SnapClass::padding: return (enabled & snap_padding) != 0;
    case SnapClass::text_baseline: return (enabled & snap_text_baselines) != 0;
    case SnapClass::joint: return (enabled & snap_joints) != 0;
    case SnapClass::bone: return (enabled & snap_bones) != 0;
    case SnapClass::artboard: return (enabled & snap_artboards) != 0;
    case SnapClass::grid: return (enabled & snap_grid) != 0;
    case SnapClass::orthogonal_constraint:
    case SnapClass::angle_constraint: return true;
  }
  return false;
}

std::vector<double> extrema_parameters(double p0, double p1, double p2,
                                       double p3) {
  std::vector<double> result;
  const double a = -p0 + 3.0 * p1 - 3.0 * p2 + p3;
  const double b = 2.0 * (p0 - 2.0 * p1 + p2);
  const double c = p1 - p0;
  constexpr double epsilon = 1.0e-14;
  if (std::abs(a) <= epsilon) {
    if (std::abs(b) > epsilon) {
      const double t = -c / b;
      if (t > 0.0 && t < 1.0) result.push_back(t);
    }
    return result;
  }
  const double discriminant = b * b - 4.0 * a * c;
  if (discriminant < 0.0) return result;
  const double root = std::sqrt(discriminant);
  for (double t : {(-b - root) / (2.0 * a), (-b + root) / (2.0 * a)}) {
    if (t > 0.0 && t < 1.0 &&
        std::ranges::find_if(result, [&](double old) {
          return std::abs(old - t) <= 1.0e-12;
        }) == result.end()) result.push_back(t);
  }
  return result;
}

std::pair<Point, double> nearest_on_curve(Point query, Point p0, Point p1,
                                          Point p2, Point p3, bool cubic) noexcept {
  if (!cubic) {
    const Point direction = sub(p3, p0);
    const double denominator = dot(direction, direction);
    const double t = denominator <= 1.0e-20 ? 0.0 :
        std::clamp(dot(sub(query, p0), direction) / denominator, 0.0, 1.0);
    return {add(p0, mul(direction, t)), t};
  }
  double best_t = 0.0;
  double best_distance = std::numeric_limits<double>::infinity();
  for (int sample = 0; sample <= 32; ++sample) {
    const double t = static_cast<double>(sample) / 32.0;
    const double candidate = distance(query, cubic_point(p0, p1, p2, p3, t));
    if (candidate < best_distance) {
      best_distance = candidate;
      best_t = t;
    }
  }
  for (int iteration = 0; iteration < 8; ++iteration) {
    const Point point = cubic_point(p0, p1, p2, p3, best_t);
    const Point first = cubic_derivative(p0, p1, p2, p3, best_t);
    const Point second = cubic_second_derivative(p0, p1, p2, p3, best_t);
    const Point offset = sub(point, query);
    const double denominator = dot(first, first) + dot(offset, second);
    if (std::abs(denominator) <= 1.0e-16) break;
    best_t = std::clamp(best_t - dot(offset, first) / denominator, 0.0, 1.0);
  }
  return {cubic_point(p0, p1, p2, p3, best_t), best_t};
}

std::string stable_value(const std::optional<Uuid>& value) {
  return value ? value->text() : std::string{};
}

Rect united_nonempty(Rect left, Rect right) noexcept {
  if (left.empty()) return right;
  if (right.empty()) return left;
  const double x = std::min(left.x, right.x);
  const double y = std::min(left.y, right.y);
  const double r = std::max(left.x + left.width, right.x + right.width);
  const double b = std::max(left.y + left.height, right.y + right.height);
  return {x, y, r - x, b - y};
}

#include "snapping_spacing_geometry.inc"

}  // namespace

SnapPreferences normalized_snap_preferences(SnapPreferences value) noexcept {
  if (!is_finite(value.grid_size)) value.grid_size = kDefaultGridSize;
  if (!is_finite(value.angle_increment_degrees))
    value.angle_increment_degrees = kDefaultAngleIncrementDegrees;
  value.grid_size = std::clamp(value.grid_size, 1.0, 10'000.0);
  value.angle_increment_degrees =
      std::clamp(value.angle_increment_degrees, 0.1, 180.0);
  return value;
}

std::uint32_t enabled_snap_classes(const SnapPreferences& raw) noexcept {
  const auto value = normalized_snap_preferences(raw);
  std::uint32_t result = snap_guides | snap_artboards;
  if (value.points) result |= snap_points;
  if (value.curve_midpoints) result |= snap_curve_midpoints;
  if (value.curves) result |= snap_curves;
  if (value.tangents) result |= snap_tangents;
  if (value.object_centers) result |= snap_object_centers;
  if (value.object_bounds) result |= snap_object_bounds;
  if (value.object_spacing) result |= snap_equal_spacing;
  if (value.padding) result |= snap_padding;
  if (value.layout_guides) result |= snap_layout_guides;
  if (value.grid) result |= snap_grid;
  if (value.text_baselines) result |= snap_text_baselines;
  if (value.joints) result |= snap_joints;
  if (value.bones) result |= snap_bones;
  return result;
}

double snapped_rotation_delta_degrees(
    double raw_delta_degrees, const SnapPreferences& raw,
    bool control_held, bool shift_held) noexcept {
  if (!is_finite(raw_delta_degrees)) return 0.0;
  const auto preferences = normalized_snap_preferences(raw);
  const double increment = shift_held ? 90.0
      : control_held ? preferences.angle_increment_degrees
      : preferences.enabled && preferences.angles
          ? preferences.angle_increment_degrees : 0.0;
  return increment > 0.0 ? std::round(raw_delta_degrees / increment) * increment
                         : raw_delta_degrees;
}

Point orthogonal_delta_in_local_axes(
    Point raw, AffineTransform object_to_world) noexcept {
  Point x_axis = normalize({object_to_world.a, object_to_world.b});
  if (length(x_axis) <= 1.0e-14) x_axis = {1.0, 0.0};
  Point y_axis{-x_axis.y, x_axis.x};
  const Point authored_y = normalize({object_to_world.c, object_to_world.d});
  if (dot(y_axis, authored_y) < 0.0) y_axis = mul(y_axis, -1.0);
  const double along_x = dot(raw, x_axis);
  const double along_y = dot(raw, y_axis);
  return std::abs(along_x) >= std::abs(along_y)
      ? mul(x_axis, along_x) : mul(y_axis, along_y);
}

std::string_view snap_class_label(SnapClass value) noexcept {
  switch (value) {
    case SnapClass::curve_anchor: return "PNT";
    case SnapClass::curve_midpoint: return "MID";
    case SnapClass::tangent: return "TAN";
    case SnapClass::curve_extremum:
    case SnapClass::curve_nearest: return "CRV";
    case SnapClass::object_center: return "CTR";
    case SnapClass::object_bound: return "BND";
    case SnapClass::equal_spacing: return "SPC";
    case SnapClass::padding: return "PAD";
    case SnapClass::text_baseline: return "TXT";
    case SnapClass::joint: return "JNT";
    case SnapClass::bone: return "BONE";
    case SnapClass::grid: return "GRD";
    case SnapClass::orthogonal_constraint: return "ORT";
    case SnapClass::angle_constraint: return "ANG";
    case SnapClass::guide:
    case SnapClass::guide_intersection: return "GDE";
    case SnapClass::layout_guide:
    case SnapClass::layout_guide_intersection: return "LAY";
    case SnapClass::artboard: return "ART";
  }
  return {};
}

#include "snapping_candidates.inc"

#include "snapping_perspective.inc"
std::optional<SnapResult> SnappingService::snap(const SnapQuery& query) const {
  if (query.plane_to_world) return snap_on_plane(query);
  return snap_candidates(query, bounds_);
}
std::optional<SnapResult> SnappingService::snap_candidates(const SnapQuery& query,
    const std::vector<BoundsCandidate>& bounds, const ProjectiveTransform* metric) const {
  const auto capture_distance = [&](Point a, Point b) {
    if (!metric) return distance(a, b) * query.world_to_view_scale;
    const auto pa = metric->map(a), pb = metric->map(b);
    return pa && pb && metric->in_front(a) && metric->in_front(b)
        ? distance(*pa, *pb) * query.world_to_view_scale : std::numeric_limits<double>::infinity();
  };
  if (!is_finite(query.moving_world.x) || !is_finite(query.moving_world.y) ||
      !is_finite(query.world_to_view_scale) || query.world_to_view_scale <= 0.0 ||
      !is_finite(query.toolkit_scale) || query.toolkit_scale <= 0.0 ||
      !query.world_to_target_local) return std::nullopt;
  // Re-check the supplied conversion instead of trusting a caller-provided flag.
  if (!inverse(*query.world_to_target_local)) return std::nullopt;
  constexpr double positional_tolerance = kSnapToleranceLogicalPixels;
  constexpr double angular_tolerance = 4.0 * std::numbers::pi / 180.0;
  Point base = query.moving_world;
  std::optional<SnapResult> directional;

  if (query.angle_constraint != AngleConstraint::none && query.gesture_origin_world) {
    const Point vector = sub(base, *query.gesture_origin_world);
    const double magnitude = length(vector);
    if (magnitude > 1.0e-14) {
      const double increment = query.angle_constraint == AngleConstraint::degrees_90
          ? std::numbers::pi / 2.0
          : query.angle_constraint == AngleConstraint::degrees_15
              ? std::numbers::pi / 12.0
              : normalized_snap_preferences(SnapPreferences{
                    .angle_increment_degrees = query.angle_increment_degrees})
                    .angle_increment_degrees * std::numbers::pi / 180.0;
      const double angle = std::atan2(vector.y, vector.x);
      const double snapped = std::round(angle / increment) * increment;
      base = add(*query.gesture_origin_world,
                 {magnitude * std::cos(snapped), magnitude * std::sin(snapped)});
      directional = SnapResult{query.moving_world, base,
          transform_point(*query.world_to_target_local, base),
          SnapClass::angle_constraint, std::nullopt,
          distance(query.moving_world, base) * query.world_to_view_scale, {}, {}};
      directional->overlays.push_back({SnapOverlayPrimitive::Kind::line,
          *query.gesture_origin_world, base,
          query.angle_constraint == AngleConstraint::degrees_90 ? "90°" : "Angle"});
    }
  } else if (query.direction_world && query.gesture_origin_world &&
             class_enabled(SnapClass::tangent, query.enabled_classes)) {
    const Point moving_direction = normalize(*query.direction_world);
    const double magnitude = distance(base, *query.gesture_origin_world);
    double best_delta = std::numeric_limits<double>::infinity();
    const DirectionCandidate* best{};
    const double world_tolerance = positional_tolerance / query.world_to_view_scale;
    const auto first_direction = std::ranges::lower_bound(
        directions_, query.gesture_origin_world->x - world_tolerance, {},
        [](const DirectionCandidate& value) { return value.world.x; });
    for (auto iterator = first_direction; iterator != directions_.end() &&
         iterator->world.x <= query.gesture_origin_world->x + world_tolerance; ++iterator) {
      const auto& candidate = *iterator;
      if (excluded(query.excluded_sources, candidate.source) ||
          excluded(query.excluded_sources, candidate.owner) ||
          distance(candidate.world, *query.gesture_origin_world) > world_tolerance) continue;
      double cosine = std::clamp(std::abs(dot(moving_direction, candidate.direction)), 0.0, 1.0);
      const double delta = std::acos(cosine);
      if (delta <= angular_tolerance &&
          (delta < best_delta || (delta == best_delta &&
           (!best || candidate.source.text() < best->source.text())))) {
        best_delta = delta;
        best = &candidate;
      }
    }
    if (best) {
      Point direction = best->direction;
      if (dot(direction, moving_direction) < 0.0) direction = mul(direction, -1.0);
      base = add(*query.gesture_origin_world, mul(direction, magnitude));
      directional = SnapResult{query.moving_world, base,
          transform_point(*query.world_to_target_local, base), SnapClass::tangent,
          best->source, distance(query.moving_world, base) * query.world_to_view_scale,
          {}, {}};
      directional->overlays.push_back({SnapOverlayPrimitive::Kind::line,
                                       *query.gesture_origin_world, base, "Tangent"});
    }
  }

  struct Choice final {
    Point point{};
    SnapClass kind{};
    std::optional<Uuid> source;
    double pixels{};
    std::size_t ordinal{};
    std::vector<Uuid> spacing;
    std::vector<SnapOverlayPrimitive> overlays;
  };
  std::optional<Choice> chosen;
  const auto consider = [&](Choice candidate, std::optional<Choice>& current) {
    if (candidate.pixels > positional_tolerance) return;
    // A nearby Layout corner captures both axes. A nearer edge must not
    // displace it, including coincident edges from other slots or frames.
    const bool corner = candidate.kind == SnapClass::layout_guide_intersection;
    if (current && corner != (current->kind == SnapClass::layout_guide_intersection)) {
      if (corner) current = std::move(candidate);
      return;
    }
    if (!current || candidate.pixels < current->pixels - 1.0e-12 ||
        (std::abs(candidate.pixels - current->pixels) <= 1.0e-12 &&
         (class_priority(candidate.kind) < class_priority(current->kind) ||
          (class_priority(candidate.kind) == class_priority(current->kind) &&
           (stable_value(candidate.source) < stable_value(current->source) ||
            (stable_value(candidate.source) == stable_value(current->source) &&
             candidate.ordinal < current->ordinal)))))) current = std::move(candidate);
  };

  const double world_tolerance = positional_tolerance / query.world_to_view_scale;
  if ((query.enabled_classes & snap_grid) != 0 && is_finite(query.grid_size) &&
      query.grid_size >= 1.0 && query.grid_size <= 10'000.0) {
    const Point point{std::round(base.x / query.grid_size) * query.grid_size,
                      std::round(base.y / query.grid_size) * query.grid_size};
    consider({point, SnapClass::grid, std::nullopt,
              distance(base, point) * query.world_to_view_scale,
              std::numeric_limits<std::size_t>::max(), {}, {}}, chosen);
  }

  const auto first_point = std::ranges::lower_bound(
      points_, base.x - world_tolerance, {},
      [](const PointCandidate& value) { return value.world.x; });
  for (auto iterator = first_point; iterator != points_.end() &&
       iterator->world.x <= base.x + world_tolerance; ++iterator) {
    const auto& candidate = *iterator;
    if (!class_enabled(candidate.kind, query.enabled_classes) ||
        (candidate.source && excluded(query.excluded_sources, *candidate.source)) ||
        (candidate.owner && excluded(query.excluded_sources, *candidate.owner))) continue;
    consider({candidate.world, candidate.kind, candidate.source,
              distance(base, candidate.world) * query.world_to_view_scale,
              candidate.ordinal, {}, {}}, chosen);
  }
  if (class_enabled(SnapClass::curve_nearest, query.enabled_classes)) {
    for (std::size_t index = 0; index < curves_.size(); ++index) {
      // Cheap distance reject on cached control bounds before exclusion lookups.
      const auto& box = curve_bounds_[index];
      if (base.x < box.min_x - world_tolerance || base.x > box.max_x + world_tolerance ||
          base.y < box.min_y - world_tolerance || base.y > box.max_y + world_tolerance) continue;
      const auto& curve = curves_[index];
      if (excluded(query.excluded_sources, curve.owner) ||
          excluded(query.excluded_sources, curve.segment)) continue;
      const auto [point, parameter] = nearest_on_curve(base, curve.p0, curve.p1,
                                                       curve.p2, curve.p3, curve.cubic);
      if (parameter <= 1.0e-8 || parameter >= 1.0 - 1.0e-8) continue;
      consider({point, SnapClass::curve_nearest, curve.segment,
                distance(base, point) * query.world_to_view_scale,
                curve.ordinal, {}, {}}, chosen);
    }
  }
  if (class_enabled(SnapClass::bone, query.enabled_classes)) {
    for (const auto& bone : bones_) {
      if (excluded(query.excluded_sources, bone.owner)) continue;
      // The nearest point between the joints; the joints themselves are joint targets.
      const Point along = sub(bone.tip, bone.base);
      const double squared = dot(along, along);
      if (!(squared > 1.0e-18)) continue;
      const double parameter = dot(sub(base, bone.base), along) / squared;
      if (parameter <= 1.0e-8 || parameter >= 1.0 - 1.0e-8) continue;
      const Point point = add(bone.base, mul(along, parameter));
      consider({point, SnapClass::bone, bone.owner,
                distance(base, point) * query.world_to_view_scale,
                bone.ordinal, {}, {}}, chosen);
    }
  }

  if ((query.enabled_classes & snap_layout_guides) != 0) {
    const auto cross = [](Point a, Point b) { return a.x * b.y - a.y * b.x; };
    for (std::size_t index = 0; index < layout_guides_.size(); ++index) {
      const auto& guide = layout_guides_[index];
      if (excluded(query.excluded_sources, guide.owner) ||
          std::ranges::any_of(guide.ancestors, [&](const Uuid& ancestor) {
            return excluded(query.excluded_sources, ancestor);
          })) continue;
      bool corner_captured{};
      if (!query.guide_direction_world) {
        for (std::size_t corner = 0; corner < guide.corners.size(); ++corner) {
          const auto point = guide.corners[corner];
          const double pixels = distance(base, point) * query.world_to_view_scale;
          if (pixels > positional_tolerance) continue;
          consider({point, SnapClass::layout_guide_intersection, guide.owner, pixels,
                    index * 4 + corner, {},
                    {{SnapOverlayPrimitive::Kind::line,
                      guide.corners[(corner + 3) % 4], point, "LAY"},
                     {SnapOverlayPrimitive::Kind::line, point,
                      guide.corners[(corner + 1) % 4], "LAY"},
                     {SnapOverlayPrimitive::Kind::point, point, {}, "LAY"}}}, chosen);
          corner_captured = true;
        }
      }
      if (corner_captured) continue;
      for (std::size_t edge = 0; edge < guide.corners.size(); ++edge) {
        const auto start = guide.corners[edge];
        const auto end = guide.corners[(edge + 1) % guide.corners.size()];
        if (base.x < std::min(start.x, end.x) - world_tolerance ||
            base.x > std::max(start.x, end.x) + world_tolerance ||
            base.y < std::min(start.y, end.y) - world_tolerance ||
            base.y > std::max(start.y, end.y) + world_tolerance) continue;
        const auto delta = sub(end, start);
        const double square_length = dot(delta, delta);
        if (square_length <= 1.0e-18) continue;
        double parameter{};
        if (query.guide_direction_world) {
          const auto direction = normalize(*query.guide_direction_world);
          const double denominator = cross(direction, delta);
          if (std::abs(denominator) <= 1.0e-9) continue;
          parameter = cross(sub(start, base), direction) / denominator;
          if (parameter < 0.0 || parameter > 1.0) continue;
        } else {
          parameter = std::clamp(dot(sub(base, start), delta) / square_length, 0.0, 1.0);
        }
        const auto point = add(start, mul(delta, parameter));
        consider({point, SnapClass::layout_guide, guide.owner,
                  distance(base, point) * query.world_to_view_scale, index * 4 + edge, {},
                  {{SnapOverlayPrimitive::Kind::line, start, end, "LAY"},
                   {SnapOverlayPrimitive::Kind::point, point, {}, "LAY"}}}, chosen);
      }
    }
  }
  if ((query.enabled_classes & snap_guides) != 0) {
    std::optional<const Guide*> vertical;
    std::optional<const Guide*> horizontal;
    double vertical_pixels = positional_tolerance + 1.0;
    double horizontal_pixels = positional_tolerance + 1.0;
    for (const auto& guide : guides_) {
      if (excluded(query.excluded_sources, guide.id)) continue;
      const double pixels = std::abs((guide.vertical ? base.x : base.y) -
                                     guide.world_position) * query.world_to_view_scale;
      if (guide.vertical && pixels < vertical_pixels) {
        vertical = &guide; vertical_pixels = pixels;
      } else if (!guide.vertical && pixels < horizontal_pixels) {
        horizontal = &guide; horizontal_pixels = pixels;
      }
    }
    if (vertical && horizontal && vertical_pixels <= positional_tolerance &&
        horizontal_pixels <= positional_tolerance &&
        std::hypot(vertical_pixels, horizontal_pixels) <= positional_tolerance) {
      const Point point{(*vertical)->world_position, (*horizontal)->world_position};
      consider({point, SnapClass::guide_intersection,
                ((*vertical)->id.text() < (*horizontal)->id.text()
                    ? (*vertical)->id : (*horizontal)->id),
                distance(base, point) * query.world_to_view_scale, 0, {}, {}}, chosen);
    } else {
      if (vertical && vertical_pixels <= positional_tolerance) {
        const Point point{(*vertical)->world_position, base.y};
        consider({point, SnapClass::guide, (*vertical)->id, vertical_pixels, 0, {},
                  {{SnapOverlayPrimitive::Kind::line, point, point,
                    "Vertical guide"}}}, chosen);
      }
      if (horizontal && horizontal_pixels <= positional_tolerance) {
        const Point point{base.x, (*horizontal)->world_position};
        consider({point, SnapClass::guide, (*horizontal)->id, horizontal_pixels, 0, {},
                  {{SnapOverlayPrimitive::Kind::line, point, point,
                    "Horizontal guide"}}}, chosen);
      }
    }
  }

  const auto add_edges = [&](const std::vector<BoundsCandidate>& values, SnapClass kind,
                             std::uint32_t bit) {
    if ((query.enabled_classes & bit) == 0) return;
    for (const auto& candidate : values) {
      if (excluded(query.excluded_sources, candidate.owner)) continue;
      const auto& b = candidate.bounds;
      for (Point point : {Point{b.x, base.y}, Point{b.x + b.width, base.y},
                          Point{base.x, b.y}, Point{base.x, b.y + b.height}}) {
        consider({point, kind, candidate.owner,
                  distance(base, point) * query.world_to_view_scale, 0, {}, {}}, chosen);
      }
    }
  };
  add_edges(artboard_bounds_, SnapClass::artboard, snap_artboards);

  // Padding is queried as its own mode so its cross-axis uniform token cannot
  // suppress ordinary equal-spacing candidates in a combined class query.
  const bool padding_query = (query.enabled_classes & snap_padding) != 0 &&
                             (query.enabled_classes & snap_equal_spacing) == 0;
  if (query.moving_bounds_world &&
      (query.enabled_classes & (snap_equal_spacing | snap_padding)) != 0) {
    const Rect moving = *query.moving_bounds_world;
    const SnapClass spacing_class = padding_query
        ? SnapClass::padding : SnapClass::equal_spacing;
    struct SpacingBounds final {
      Rect bounds{};
      Uuid owner;
    };
    for (const bool horizontal : {true, false}) {
      if (query.equal_spacing_axis &&
          (*query.equal_spacing_axis == SnapAxis::horizontal) != horizontal)
        continue;
      std::vector<SpacingBounds> aligned;
      for (const auto& candidate : bounds) {
        if (!excluded(query.excluded_sources, candidate.owner) &&
            perpendicular_overlap(moving, candidate.bounds, horizontal)) {
          aligned.push_back({candidate.bounds, candidate.owner});
        }
      }
      std::ranges::sort(aligned, [horizontal](const auto& left, const auto& right) {
        const double left_minimum = rect_minimum(left.bounds, horizontal);
        const double right_minimum = rect_minimum(right.bounds, horizontal);
        if (left_minimum != right_minimum) return left_minimum < right_minimum;
        const double left_far = rect_far_edge(left.bounds, horizontal);
        const double right_far = rect_far_edge(right.bounds, horizontal);
        if (left_far != right_far) return left_far < right_far;
        return left.owner.text() < right.owner.text();
      });
      if (aligned.empty() ||
          (padding_query && !query.equal_spacing_resize_edge))
        continue;

      std::size_t ordinal{};
      if (query.equal_spacing_resize_edge) {
        const SnapResizeEdge edge = *query.equal_spacing_resize_edge;
        const double current_edge = edge == SnapResizeEdge::minimum
            ? rect_minimum(moving, horizontal)
            : rect_far_edge(moving, horizontal);
        if (padding_query) {
#include "snapping_padding.inc"
          continue;
        }
        const auto add_resize_candidate = [&](double target_edge,
                                              const SpacingBounds& first,
                                              const SpacingBounds& second,
                                              Rect gap_one_before,
                                              Rect gap_one_after,
                                              Rect gap_two_before,
                                              Rect gap_two_after) {
          const Rect resized = resized_on_axis(moving, horizontal, edge, target_edge);
          if (rect_size(resized, horizontal) <= 1.0e-9) return;
          const double correction = target_edge - current_edge;
          const double pixels = capture_distance(base,
              horizontal ? Point{base.x + correction, base.y} : Point{base.x, base.y + correction});
          const std::size_t candidate_ordinal = ordinal++;
          if (pixels > kSnapToleranceLogicalPixels) return;
          Point point = base;
          if (horizontal) point.x += correction;
          else point.y += correction;
          consider({point, spacing_class, first.owner, pixels,
                    candidate_ordinal, {first.owner, second.owner},
                    {spacing_dimension(horizontal, gap_one_before, gap_one_after),
                     spacing_dimension(horizontal, gap_two_before, gap_two_after)}},
                   chosen);
        };
        for (std::size_t before_index = 0;
             before_index + 1 < aligned.size(); ++before_index) {
          const auto& before = aligned[before_index];
          const double disjoint_minimum =
              rect_far_edge(before.bounds, horizontal) + 1.0e-9;
          const auto after_iterator = std::lower_bound(
              aligned.begin() + static_cast<std::ptrdiff_t>(before_index + 1),
              aligned.end(), disjoint_minimum,
              [horizontal](const SpacingBounds& value, double minimum) {
                return rect_minimum(value.bounds, horizontal) < minimum;
              });
          if (after_iterator == aligned.end()) continue;
          const auto& after = *after_iterator;
          const double gap = rect_minimum(after.bounds, horizontal) -
                             rect_far_edge(before.bounds, horizontal);
          if (edge == SnapResizeEdge::minimum) {
            const double target = rect_far_edge(after.bounds, horizontal) + gap;
            const Rect resized = resized_on_axis(moving, horizontal, edge, target);
            add_resize_candidate(target, before, after,
                                 before.bounds, after.bounds,
                                 after.bounds, resized);
          } else {
            const double target = rect_minimum(before.bounds, horizontal) - gap;
            const Rect resized = resized_on_axis(moving, horizontal, edge, target);
            add_resize_candidate(target, before, after,
                                 resized, before.bounds,
                                 before.bounds, after.bounds);
          }
        }

        const SpacingBounds* before{};
        const SpacingBounds* after{};
        for (const auto& candidate : aligned) {
          if (rect_far_edge(candidate.bounds, horizontal) <=
              rect_minimum(moving, horizontal) + 1.0e-9) {
            if (!before || rect_far_edge(candidate.bounds, horizontal) >
                               rect_far_edge(before->bounds, horizontal))
              before = &candidate;
          }
          if (rect_minimum(candidate.bounds, horizontal) >=
              rect_far_edge(moving, horizontal) - 1.0e-9) {
            if (!after || rect_minimum(candidate.bounds, horizontal) <
                              rect_minimum(after->bounds, horizontal))
              after = &candidate;
          }
        }
        if (before && after) {
          if (edge == SnapResizeEdge::maximum) {
            const double fixed_gap = rect_minimum(moving, horizontal) -
                                     rect_far_edge(before->bounds, horizontal);
            const double target = rect_minimum(after->bounds, horizontal) - fixed_gap;
            const Rect resized = resized_on_axis(moving, horizontal, edge, target);
            if (fixed_gap > 1.0e-9)
              add_resize_candidate(target, *before, *after,
                                   before->bounds, resized,
                                   resized, after->bounds);
          } else {
            const double fixed_gap = rect_minimum(after->bounds, horizontal) -
                                     rect_far_edge(moving, horizontal);
            const double target = rect_far_edge(before->bounds, horizontal) + fixed_gap;
            const Rect resized = resized_on_axis(moving, horizontal, edge, target);
            if (fixed_gap > 1.0e-9)
              add_resize_candidate(target, *before, *after,
                                   before->bounds, resized,
                                   resized, after->bounds);
          }
        }
        continue;
      }
      if (aligned.size() < 2) continue;

      const auto add_candidate = [&](double minimum,
                                     const SpacingBounds& first,
                                     const SpacingBounds& second,
                                     Rect gap_one_before, Rect gap_one_after,
                                     Rect gap_two_before, Rect gap_two_after) {
        Point point = base;
        const double correction = minimum - rect_minimum(moving, horizontal);
        const double pixels = capture_distance(base,
            horizontal ? Point{base.x + correction, base.y} : Point{base.x, base.y + correction});
        const std::size_t candidate_ordinal = ordinal++;
        if (pixels > kSnapToleranceLogicalPixels) return;
        if (horizontal) point.x += correction;
        else point.y += correction;
        consider({point, spacing_class, first.owner, pixels,
                  candidate_ordinal, {first.owner, second.owner},
                  {spacing_dimension(horizontal, gap_one_before, gap_one_after),
                   spacing_dimension(horizontal, gap_two_before, gap_two_after)}},
                 chosen);
      };

      for (std::size_t before_index = 0;
           before_index + 1 < aligned.size(); ++before_index) {
        const auto& before = aligned[before_index];
        const double disjoint_minimum =
            rect_far_edge(before.bounds, horizontal) + 1.0e-9;
        const auto after_iterator = std::lower_bound(
            aligned.begin() + static_cast<std::ptrdiff_t>(before_index + 1),
            aligned.end(), disjoint_minimum,
            [horizontal](const SpacingBounds& value, double minimum) {
              return rect_minimum(value.bounds, horizontal) < minimum;
            });
        if (after_iterator == aligned.end()) continue;
        const auto& after = *after_iterator;
        const double gap = rect_minimum(after.bounds, horizontal) -
                           rect_far_edge(before.bounds, horizontal);

        const double after_minimum = rect_far_edge(after.bounds, horizontal) + gap;
        const Rect moved_after = moved_on_axis(moving, horizontal, after_minimum);
        add_candidate(after_minimum, before, after,
                      before.bounds, after.bounds, after.bounds, moved_after);

        const double before_minimum = rect_minimum(before.bounds, horizontal) -
                                      gap - rect_size(moving, horizontal);
        const Rect moved_before = moved_on_axis(moving, horizontal, before_minimum);
        add_candidate(before_minimum, before, after,
                      moved_before, before.bounds, before.bounds, after.bounds);
      }

      const double moving_minimum = rect_minimum(moving, horizontal);
      const double moving_maximum = rect_far_edge(moving, horizontal);
      const SpacingBounds* before{};
      const SpacingBounds* after{};
      for (const auto& candidate : aligned) {
        if (rect_far_edge(candidate.bounds, horizontal) <= moving_minimum + 1.0e-9)
          before = &candidate;
        if (!after && rect_minimum(candidate.bounds, horizontal) >=
                          moving_maximum - 1.0e-9)
          after = &candidate;
      }
      if (before && after) {
        const double centered_minimum =
            (rect_far_edge(before->bounds, horizontal) +
             rect_minimum(after->bounds, horizontal) -
             rect_size(moving, horizontal)) * 0.5;
        const double gap = centered_minimum -
                           rect_far_edge(before->bounds, horizontal);
        if (gap > 1.0e-9) {
          const Rect centered = moved_on_axis(moving, horizontal, centered_minimum);
          add_candidate(centered_minimum, *before, *after,
                        before->bounds, centered, centered, after->bounds);
        }
      }
    }
  }

  if (!chosen) return directional;
  SnapResult result;
  result.input_world = query.moving_world;
  result.snapped_world = chosen->point;
  result.snapped_local = transform_point(*query.world_to_target_local, chosen->point);
  result.target_class = chosen->kind;
  result.source = chosen->source;
  result.distance_view_pixels = chosen->pixels;
  result.equal_spacing_sources = std::move(chosen->spacing);
  result.overlays = std::move(chosen->overlays);
  if (result.target_class == SnapClass::padding)
    for (auto& overlay : result.overlays) overlay.label = "PAD";
  if (result.overlays.empty())
    result.overlays.push_back({SnapOverlayPrimitive::Kind::point,
                               result.snapped_world, {}, "Snap"});
  return result;
}

std::size_t SnappingService::candidate_count() const noexcept {
  return points_.size() + curves_.size() + bones_.size() + directions_.size() + guides_.size() +
         layout_guides_.size() * 4;
}

}  // namespace vecto::core
