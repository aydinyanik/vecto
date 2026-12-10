#include "path_field_spline_3d.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/spline_3d.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
namespace {

// Segments per box: a search visits a box only when it can beat the best distance so far.
constexpr std::size_t kBoxSegments = 16;

// The curve is sampled within this many Field-local units, as the particle path table is.
constexpr double kFieldTolerance = 0.25;

double clamp01(double value) noexcept { return std::max(0.0, std::min(1.0, value)); }

double distance_squared(const SpatialPoint& a, const SpatialPoint& b) noexcept {
  const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
  return x * x + y * y + z * z;
}

// Squared distance from `point` to the box [low, high]; zero inside it.
double box_distance_squared(const SpatialPoint& low, const SpatialPoint& high, const SpatialPoint& point) noexcept {
  const auto axis = [](double low_value, double high_value, double value) {
    return std::max({low_value - value, value - high_value, 0.0});
  };
  const double x = axis(low.x, high.x, point.x);
  const double y = axis(low.y, high.y, point.y);
  const double z = axis(low.z, high.z, point.z);
  return x * x + y * y + z * z;
}

}  // namespace

SpatialPoint path_field_point(const SpatialPathFrame& frame, SpatialPoint point) noexcept {
  const auto on_plane = frame.plane_from_world.map(point);
  const auto plane = transform_point(frame.field_from_plane, {on_plane.x, on_plane.y});
  return {plane.x, plane.y, on_plane.z};
}

std::shared_ptr<const PathFieldSpline3D> PathFieldSpline3D::prepare(
    const Document& document, const Uuid& path, const SpatialPathFrame& frame) {
  const auto* spline = document.splines_3d.find(path);
  if (!spline || spline_3d_flat(*spline)) return nullptr;

  const auto& map = frame.field_from_plane;
  const double scale = std::max(std::hypot(map.a, map.b), std::hypot(map.c, map.d));
  if (!(scale > 0.0) || !std::isfinite(scale)) return nullptr;

  // A local point's place in the frame: over the plane where its Z axis carries it.
  const auto place = [&](const SpatialPoint& local) {
    const auto plane = transform_point(map, {local.x + local.z * frame.depth[0], local.y + local.z * frame.depth[1]});
    return SpatialPoint{plane.x, plane.y, local.z * frame.depth[2]};
  };

  auto result = std::make_shared<PathFieldSpline3D>();
  for (const auto& line : spline_3d_polylines_within(*spline, kFieldTolerance / scale)) {
    const std::size_t count = line.points.size();
    const std::size_t edges = count < 2 ? 0 : line.closed ? count : count - 1;
    for (std::size_t edge = 0; edge < edges; ++edge) {
      const auto start = place(line.points[edge]);
      const auto end = place(line.points[(edge + 1) % count]);
      const double length = std::sqrt(distance_squared(start, end));
      if (!(length > 0.0) || !std::isfinite(length)) continue;
      result->segments_.push_back({start, end, result->total_length_, length});
      result->total_length_ += length;
    }
  }
  if (result->segments_.empty()) return nullptr;
  result->build_boxes();
  return result;
}

void PathFieldSpline3D::build_boxes() {
  for (std::size_t first = 0; first < segments_.size(); first += kBoxSegments) {
    Box box;
    box.first = first;
    box.count = std::min(kBoxSegments, segments_.size() - first);
    const double infinity = std::numeric_limits<double>::infinity();
    box.low = {infinity, infinity, infinity};
    box.high = {-infinity, -infinity, -infinity};
    for (std::size_t index = first; index < first + box.count; ++index) {
      for (const auto& corner : {segments_[index].start, segments_[index].end}) {
        box.low = {std::min(box.low.x, corner.x), std::min(box.low.y, corner.y), std::min(box.low.z, corner.z)};
        box.high = {std::max(box.high.x, corner.x), std::max(box.high.y, corner.y), std::max(box.high.z, corner.z)};
      }
    }
    boxes_.push_back(box);
  }
}

std::optional<PathFieldSpline3D::Nearest> PathFieldSpline3D::nearest(
    SpatialPoint point, double limit, double low, double high) const noexcept {
  // Ties keep the earliest point along the curve, as the 2D reference does.
  std::optional<Nearest> best;
  double reach = limit * limit;
  for (const auto& box : boxes_) {
    if (box_distance_squared(box.low, box.high, point) > reach) continue;
    for (std::size_t index = box.first; index < box.first + box.count; ++index) {
      const auto& segment = segments_[index];
      // The part of this segment inside the trimmed range.
      const double from = std::max(0.0, (low - segment.start_length) / segment.length);
      const double to = std::min(1.0, (high - segment.start_length) / segment.length);
      if (!(from <= to)) continue;
      const SpatialPoint along{segment.end.x - segment.start.x, segment.end.y - segment.start.y,
                               segment.end.z - segment.start.z};
      const double projected = ((point.x - segment.start.x) * along.x + (point.y - segment.start.y) * along.y +
                                (point.z - segment.start.z) * along.z) / (segment.length * segment.length);
      const double t = std::clamp(projected, from, to);
      const SpatialPoint closest{segment.start.x + t * along.x, segment.start.y + t * along.y,
                                 segment.start.z + t * along.z};
      const double distance = distance_squared(closest, point);
      if (distance > reach || (best && !(distance < best->distance_squared))) continue;
      best = Nearest{distance, segment.start_length + t * segment.length};
      reach = distance;
    }
  }
  return best;
}

std::optional<double> PathFieldSpline3D::value(
    const FieldIntent& field, double radius, SpatialPoint point) const noexcept {
  if (total_length_ <= 0.0) return std::nullopt;
  // Only pieces within the radius can contribute; a negative or NaN radius is unbounded.
  const double limit = !(radius >= 0.0) || !std::isfinite(radius) ? std::numeric_limits<double>::infinity() : radius;
  // Start and End trim the curve itself, so a trimmed end stays rounded.
  const double low = (field.path_start - field.path_offset) * total_length_;
  const double high = (field.path_end - field.path_offset) * total_length_;
  const auto found = nearest(point, limit, low, high);
  if (!found) return std::nullopt;
  const double influence = clamp01(1.0 - std::sqrt(found->distance_squared) / radius);
  if (!(influence > 0.0)) return std::nullopt;
  const double shifted = found->length / total_length_ + field.path_offset;
  const double along = std::clamp((shifted - field.path_start) / (field.path_end - field.path_start), 0.0, 1.0);
  const auto remapped = evaluate_spline_profile(field.path_along_remap, along);
  if (!remapped) return std::nullopt;
  return influence * clamp01(*remapped);
}

}  // namespace vecto::core
