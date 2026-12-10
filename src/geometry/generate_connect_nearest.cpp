#include "vecto/geometry/generate.hpp"
#include "point_math.hpp"
#include "spatial_hash_grid.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vecto::geometry {
namespace {

using core::CanonicalPath;
using core::PathElement;
using core::PathVerb;
using core::Point;

constexpr double kEpsilon = 1.0e-8;
// Object-space and the same at every quality: flattened curve points are the
// connection nodes, so a finer export tolerance would add links the preview lacks.
constexpr double kFlattenTolerance = 0.25;
constexpr std::size_t kMaximumPoints = 100'000;
constexpr std::size_t kExactPointLimit = 256;
constexpr std::size_t kMaximumCandidatesPerPoint = 48;

struct Edge final {
  std::size_t a{};
  std::size_t b{};
};

struct EdgeCandidate final {
  Edge edge;
  double distance_squared{};
};

struct QuantizedPoint final {
  std::int64_t x{};
  std::int64_t y{};
  friend bool operator==(QuantizedPoint, QuantizedPoint) = default;
};

struct QuantizedPointHash final {
  std::size_t operator()(QuantizedPoint point) const noexcept {
    const auto x = static_cast<std::uint64_t>(point.x);
    const auto y = static_cast<std::uint64_t>(point.y);
    return static_cast<std::size_t>(x ^ (y + 0x9e3779b97f4a7c15ULL +
                                         (x << 6U) + (x >> 2U)));
  }
};

struct KdNode final {
  std::size_t point{};
  std::size_t lower{(std::numeric_limits<std::size_t>::max)()};
  std::size_t upper{(std::numeric_limits<std::size_t>::max)()};
  std::uint8_t axis{};
};

struct NearestCandidate final {
  std::size_t point{};
  double distance_squared{};
};

[[nodiscard]] double squared_distance(Point left, Point right) noexcept {
  const double dx = right.x - left.x;
  const double dy = right.y - left.y;
  return dx * dx + dy * dy;
}

[[nodiscard]] bool finite_point(Point point) noexcept {
  return point_math::finite_point(point) &&
      std::abs(point.x) <= core::kMaximumPointCloudCoordinate &&
      std::abs(point.y) <= core::kMaximumPointCloudCoordinate;
}

[[nodiscard]] double line_distance(Point point, Point start, Point end) noexcept {
  const double dx = end.x - start.x;
  const double dy = end.y - start.y;
  const double squared = dx * dx + dy * dy;
  const double t = squared > 0.0
      ? std::clamp(((point.x - start.x) * dx + (point.y - start.y) * dy) / squared, 0.0, 1.0)
      : 0.0;
  return std::hypot(point.x - start.x - t * dx, point.y - start.y - t * dy);
}

bool append_cubic_samples(Point p0, Point p1, Point p2, Point p3, int depth,
                          std::vector<Point>& points) {
  const auto is_flat = [](const std::array<Point, 4>& p) {
    return line_distance(p[1], p[0], p[3]) <= kFlattenTolerance &&
           line_distance(p[2], p[0], p[3]) <= kFlattenTolerance;
  };
  const auto emit_piece = [&](const std::array<Point, 4>& p) {
    points.push_back(p[3]);
    return points.size() <= kMaximumPoints;
  };
  return point_math::subdivide_cubic(std::array{p0, p1, p2, p3}, depth, 14, true, is_flat, emit_piece);
}

bool append_path_points(const CanonicalPath& path, std::vector<Point>& points) {
  Point cursor{};
  bool active = false;
  for (const auto& element : path.elements) {
    switch (element.verb) {
      case PathVerb::move:
        cursor = element.points[0];
        points.push_back(cursor);
        active = true;
        break;
      case PathVerb::line:
        if (!active) break;
        cursor = element.points[0];
        points.push_back(cursor);
        break;
      case PathVerb::quadratic: {
        if (!active) break;
        const Point control = element.points[0];
        const Point end = element.points[1];
        const Point first{cursor.x + (control.x - cursor.x) * (2.0 / 3.0),
                          cursor.y + (control.y - cursor.y) * (2.0 / 3.0)};
        const Point second{end.x + (control.x - end.x) * (2.0 / 3.0),
                           end.y + (control.y - end.y) * (2.0 / 3.0)};
        if (!append_cubic_samples(cursor, first, second, end, 0, points))
          return false;
        cursor = end;
        break;
      }
      case PathVerb::cubic:
        if (!active) break;
        if (!append_cubic_samples(cursor, element.points[0], element.points[1],
                                  element.points[2], 0, points))
          return false;
        cursor = element.points[2];
        break;
      case PathVerb::close:
        // The contour start was already contributed. Do not duplicate it.
        active = false;
        break;
    }
    if (points.size() > kMaximumPoints) return false;
  }
  return true;
}

bool unique_points(std::vector<Point>& points) {
  std::unordered_set<QuantizedPoint, QuantizedPointHash> seen;
  seen.reserve(points.size());
  std::vector<Point> unique;
  unique.reserve(points.size());
  for (const Point point : points) {
    if (!finite_point(point)) return false;
    const QuantizedPoint key{
        static_cast<std::int64_t>(std::llround(point.x / kEpsilon)),
        static_cast<std::int64_t>(std::llround(point.y / kEpsilon))};
    if (!seen.insert(key).second) continue;
    unique.push_back(point);
    if (unique.size() > kMaximumPoints) return false;
  }
  points = std::move(unique);
  return true;
}

std::size_t build_kd_tree(const std::vector<Point>& points,
                          std::vector<std::size_t>& indices,
                          std::size_t begin, std::size_t end,
                          std::uint8_t axis, std::vector<KdNode>& nodes) {
  constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
  if (begin == end) return none;
  const std::size_t middle = begin + (end - begin) / 2;
  const auto compare = [&](std::size_t left, std::size_t right) {
    const Point a = points[left];
    const Point b = points[right];
    const double primary = axis == 0 ? a.x - b.x : a.y - b.y;
    if (primary != 0.0) return primary < 0.0;
    const double secondary = axis == 0 ? a.y - b.y : a.x - b.x;
    return secondary != 0.0 ? secondary < 0.0 : left < right;
  };
  std::nth_element(indices.begin() + static_cast<std::ptrdiff_t>(begin),
                   indices.begin() + static_cast<std::ptrdiff_t>(middle),
                   indices.begin() + static_cast<std::ptrdiff_t>(end), compare);
  const std::size_t node_index = nodes.size();
  nodes.push_back({indices[middle], none, none, axis});
  const std::uint8_t next_axis = static_cast<std::uint8_t>(1U - axis);
  nodes[node_index].lower = build_kd_tree(points, indices, begin, middle,
                                          next_axis, nodes);
  nodes[node_index].upper = build_kd_tree(points, indices, middle + 1, end,
                                          next_axis, nodes);
  return node_index;
}

void insert_nearest(std::vector<NearestCandidate>& candidates,
                    NearestCandidate candidate, std::size_t limit) {
  const auto position = std::lower_bound(
      candidates.begin(), candidates.end(), candidate,
      [](const NearestCandidate& left, const NearestCandidate& right) {
        return left.distance_squared < right.distance_squared ||
            (left.distance_squared == right.distance_squared &&
             left.point < right.point);
      });
  candidates.insert(position, candidate);
  if (candidates.size() > limit) candidates.pop_back();
}

void query_kd_tree(std::size_t node_index, const std::vector<KdNode>& nodes,
                   const std::vector<Point>& points, std::size_t source_index,
                   double maximum_distance_squared, std::size_t limit,
                   std::vector<NearestCandidate>& candidates) {
  constexpr std::size_t none = (std::numeric_limits<std::size_t>::max)();
  if (node_index == none) return;
  const KdNode& node = nodes[node_index];
  const Point source = points[source_index];
  const Point point = points[node.point];
  const double delta = node.axis == 0 ? source.x - point.x
                                      : source.y - point.y;
  const std::size_t near = delta <= 0.0 ? node.lower : node.upper;
  const std::size_t far = delta <= 0.0 ? node.upper : node.lower;
  query_kd_tree(near, nodes, points, source_index, maximum_distance_squared,
                limit, candidates);
  if (node.point != source_index) {
    const double candidate_distance = squared_distance(source, point);
    if (candidate_distance <= maximum_distance_squared + kEpsilon)
      insert_nearest(candidates, {node.point, candidate_distance}, limit);
  }
  const double search_distance = candidates.size() < limit
      ? maximum_distance_squared
      : std::min(maximum_distance_squared,
                 candidates.back().distance_squared);
  if (delta * delta <= search_distance + kEpsilon)
    query_kd_tree(far, nodes, points, source_index, maximum_distance_squared,
                  limit, candidates);
}

std::optional<std::vector<EdgeCandidate>> grid_candidates(
    const std::vector<Point>& points, double maximum_distance,
    double maximum_distance_squared, std::uint32_t links) {
  SpatialHashGrid grid{maximum_distance};
  grid.reserve(points.size());
  std::size_t maximum_occupancy{};
  for (std::size_t index = 0; index < points.size(); ++index)
    maximum_occupancy = std::max(maximum_occupancy, grid.insert(points[index], index));
  // A grid is substantially faster for normal dispersed clouds. Extremely
  // clustered clouds use the KD tree so one occupied cell cannot degrade into
  // an unbounded quadratic scan.
  if (maximum_occupancy > 256) return std::nullopt;

  const std::size_t per_point_limit = std::min<std::size_t>(
      kMaximumCandidatesPerPoint, std::max<std::size_t>(4, links * 2U));
  std::unordered_set<std::uint64_t> seen;
  seen.reserve(points.size() * per_point_limit);
  std::vector<EdgeCandidate> output;
  output.reserve(points.size() * per_point_limit / 2U);
  for (std::size_t index = 0; index < points.size(); ++index) {
    const HashGridCell center = grid.cell(points[index]);
    std::vector<NearestCandidate> nearest;
    nearest.reserve(per_point_limit + 1U);
    for (std::int64_t row = center.y - 1; row <= center.y + 1; ++row) {
      for (std::int64_t column = center.x - 1;
           column <= center.x + 1; ++column) {
        const auto* found = grid.bucket({column, row});
        if (!found) continue;
        for (const std::size_t candidate : *found) {
          if (candidate == index) continue;
          const double candidate_distance = squared_distance(
              points[index], points[candidate]);
          if (candidate_distance <= maximum_distance_squared + kEpsilon)
            insert_nearest(nearest, {candidate, candidate_distance},
                           per_point_limit);
        }
      }
    }
    for (const auto& candidate : nearest) {
      const std::size_t a = std::min(index, candidate.point);
      const std::size_t b = std::max(index, candidate.point);
      const std::uint64_t key = static_cast<std::uint64_t>(a) * points.size() + b;
      if (seen.insert(key).second)
        output.push_back({{a, b}, candidate.distance_squared});
    }
  }
  return output;
}

std::vector<EdgeCandidate> approximate_candidates(
    const std::vector<Point>& points, double maximum_distance,
    double maximum_distance_squared, std::uint32_t links) {
  if (auto candidates = grid_candidates(
          points, maximum_distance, maximum_distance_squared, links))
    return std::move(*candidates);
  std::vector<std::size_t> indices(points.size());
  std::iota(indices.begin(), indices.end(), 0);
  std::vector<KdNode> nodes;
  nodes.reserve(points.size());
  const std::size_t root = build_kd_tree(points, indices, 0, indices.size(),
                                         0, nodes);
  const std::size_t per_point_limit = std::min<std::size_t>(
      kMaximumCandidatesPerPoint, std::max<std::size_t>(4, links * 2U));
  std::unordered_set<std::uint64_t> seen;
  seen.reserve(points.size() * per_point_limit);
  std::vector<EdgeCandidate> output;
  output.reserve(points.size() * per_point_limit / 2U);
  for (std::size_t index = 0; index < points.size(); ++index) {
    std::vector<NearestCandidate> nearest;
    nearest.reserve(per_point_limit + 1);
    query_kd_tree(root, nodes, points, index, maximum_distance_squared,
                  per_point_limit, nearest);
    for (const auto& candidate : nearest) {
      const std::size_t a = std::min(index, candidate.point);
      const std::size_t b = std::max(index, candidate.point);
      const std::uint64_t key = static_cast<std::uint64_t>(a) * points.size() + b;
      if (seen.insert(key).second)
        output.push_back({{a, b}, candidate.distance_squared});
    }
  }
  return output;
}

CanonicalPath path_from_edges(const std::vector<Point>& points,
                              const std::vector<Edge>& edges) {
  CanonicalPath path;
  if (edges.empty()) return path;
  Point minimum = points[edges.front().a];
  Point maximum = minimum;
  const auto include = [&](Point point, Point& low, Point& high) {
    low.x = std::min(low.x, point.x);
    low.y = std::min(low.y, point.y);
    high.x = std::max(high.x, point.x);
    high.y = std::max(high.y, point.y);
  };
  path.elements.reserve(edges.size() * 2U);
  for (const Edge edge : edges) {
    const Point start = points[edge.a];
    const Point end = points[edge.b];
    path.elements.push_back({PathVerb::move, {{start, {}, {}}}});
    path.elements.push_back({PathVerb::line, {{end, {}, {}}}});
    include(start, minimum, maximum);
    include(end, minimum, maximum);
  }
  path.bounds = {minimum.x, minimum.y, maximum.x - minimum.x,
                 maximum.y - minimum.y};
  return path;
}

}  // namespace

GenerateResult evaluate_connect_nearest(
    const std::vector<CanonicalPath>& paths, std::span<const Point> points,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments,
    const ConnectNearestPointEffect& point_effect) {
  GenerateResult result;
  if (!std::isfinite(intent.connect_max_distance) ||
      intent.connect_max_distance <= 0.0 || intent.connect_links < 1 ||
      intent.connect_links > core::kMaximumConnectNearestLinks) {
    result.overflow = true;
    return result;
  }

  std::vector<Point> unique(points.begin(), points.end());
  if (unique.size() > kMaximumPoints) {
    result.overflow = true;
    return result;
  }
  for (const auto& path : paths) {
    if (!append_path_points(path, unique)) {
      result.overflow = true;
      return result;
    }
  }
  if (!unique_points(unique)) {
    result.overflow = true;
    return result;
  }
  if (point_effect && !point_effect(unique)) {
    result.overflow = true;
    return result;
  }
  // Effectors can collapse multiple members onto the same position.
  if (!unique_points(unique)) {
    result.overflow = true;
    return result;
  }
  if (unique.size() < 2) {
    result.valid_empty = true;
    return result;
  }

  const double maximum_distance_squared =
      intent.connect_max_distance * intent.connect_max_distance;
  std::vector<EdgeCandidate> candidates;
  if (unique.size() <= kExactPointLimit) {
    candidates.reserve(unique.size() * (unique.size() - 1U) / 2U);
    for (std::size_t left = 0; left < unique.size(); ++left) {
      for (std::size_t right = left + 1; right < unique.size(); ++right) {
        const double candidate_distance = squared_distance(unique[left],
                                                            unique[right]);
        if (candidate_distance <= maximum_distance_squared + kEpsilon)
          candidates.push_back({{left, right}, candidate_distance});
      }
    }
  } else {
    candidates = approximate_candidates(unique, intent.connect_max_distance,
                                         maximum_distance_squared,
                                         intent.connect_links);
  }
  std::ranges::sort(candidates, [](const EdgeCandidate& left,
                                  const EdgeCandidate& right) {
    if (left.distance_squared != right.distance_squared)
      return left.distance_squared < right.distance_squared;
    if (left.edge.a != right.edge.a) return left.edge.a < right.edge.a;
    return left.edge.b < right.edge.b;
  });

  std::vector<std::uint32_t> degree(unique.size());
  std::vector<Edge> edges;
  edges.reserve(std::min<std::size_t>(
      max_output_segments,
      unique.size() * static_cast<std::size_t>(intent.connect_links) / 2U));
  for (const auto& candidate : candidates) {
    if (degree[candidate.edge.a] >= intent.connect_links ||
        degree[candidate.edge.b] >= intent.connect_links)
      continue;
    if (edges.size() == max_output_segments) {
      result.overflow = true;
      return result;
    }
    edges.push_back(candidate.edge);
    ++degree[candidate.edge.a];
    ++degree[candidate.edge.b];
  }
  if (edges.empty()) {
    result.valid_empty = true;
    return result;
  }
  result.paths.push_back(
      {path_from_edges(unique, edges), GenerateRole::primary});
  return result;
}

}  // namespace vecto::geometry
