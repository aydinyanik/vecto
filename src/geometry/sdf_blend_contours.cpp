#include "sdf_blend_internal.hpp"
#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>

namespace vecto::geometry::sdf_detail {
namespace {

struct VertexKey final {
  char kind{};
  std::size_t row{}, column{};
  friend auto operator<=>(const VertexKey&, const VertexKey&) = default;
};

struct Vertex final {
  VertexKey key;
  ContourSample sample;
};

struct Edge final { std::size_t first{}, second{}; };

std::vector<std::pair<int, int>> edge_pairs(int mask,
                                            const std::array<double, 4>& values) {
  switch (mask) {
    case 0: case 15: return {};
    case 1: return {{3, 0}}; case 2: return {{0, 1}};
    case 3: return {{3, 1}}; case 4: return {{1, 2}};
    case 6: return {{0, 2}}; case 7: return {{3, 2}};
    case 8: return {{2, 3}}; case 9: return {{0, 2}};
    case 11: return {{1, 2}}; case 12: return {{1, 3}};
    case 13: return {{0, 1}}; case 14: return {{3, 0}};
    case 5: case 10: {
      const double determinant = values[0] * values[2] - values[1] * values[3];
      const bool negative_connected = mask == 5 ? determinant >= 0.0
                                                : determinant <= 0.0;
      if (mask == 5)
        return negative_connected ? std::vector<std::pair<int, int>>{{0, 1}, {2, 3}}
                                  : std::vector<std::pair<int, int>>{{3, 0}, {1, 2}};
      return negative_connected ? std::vector<std::pair<int, int>>{{3, 0}, {1, 2}}
                                : std::vector<std::pair<int, int>>{{0, 1}, {2, 3}};
    }
    default: throw std::runtime_error("unknown marching-squares case");
  }
}

std::size_t edge_vertex(int edge, std::size_t column, std::size_t row,
                        const Grid& grid, const std::array<double, 4>& corners,
                        std::map<VertexKey, std::size_t>& cache,
                        std::vector<Vertex>& vertices) {
  const bool horizontal = edge == 0 || edge == 2;
  const std::size_t edge_column = edge == 1 ? column + 1 : column;
  const std::size_t edge_row = edge == 2 ? row + 1 : row;
  const int first_corner = edge == 0 ? 0 : edge == 1 ? 1 : edge == 2 ? 3 : 0;
  const int second_corner = edge == 0 ? 1 : edge == 1 ? 2 : edge == 2 ? 2 : 3;
  const double first_value = corners[first_corner];
  const double denominator = first_value - corners[second_corner];
  const double amount = denominator == 0.0 ? 0.5
      : std::clamp(first_value / denominator, 0.0, 1.0);
  const std::size_t second_column = horizontal ? edge_column + 1 : edge_column;
  const std::size_t second_row = horizontal ? edge_row : edge_row + 1;
  const VertexKey key = amount == 0.0 ? VertexKey{'p', edge_row, edge_column}
      : amount == 1.0 ? VertexKey{'p', second_row, second_column}
      : VertexKey{horizontal ? 'h' : 'v', edge_row, edge_column};
  if (const auto found = cache.find(key); found != cache.end()) return found->second;

  const double grid_x = edge_column +
      (static_cast<double>(second_column) - edge_column) * amount;
  const double grid_y = edge_row +
      (static_cast<double>(second_row) - edge_row) * amount;
  const double u = edge == 1 ? 1.0 : edge == 3 ? 0.0 : amount;
  const double v = edge == 0 ? 0.0 : edge == 2 ? 1.0 : amount;
  const double gradient_x = (1.0 - v) * (corners[1] - corners[0]) +
      v * (corners[2] - corners[3]);
  const double gradient_y = (1.0 - u) * (corners[3] - corners[0]) +
      u * (corners[2] - corners[1]);
  const double gradient_length = std::hypot(gradient_x, gradient_y);
  ContourSample sample{{grid.origin_x + grid_x * grid.cell_size,
                        grid.origin_y + grid_y * grid.cell_size}, std::nullopt};
  if (gradient_length > std::numeric_limits<double>::epsilon() * grid.cell_size)
    sample.tangent = core::Point{-gradient_y / gradient_length,
                                 gradient_x / gradient_length};
  const auto index = vertices.size();
  vertices.push_back({key, sample});
  cache.emplace(key, index);
  return index;
}

bool same_point(core::Point first, core::Point second) {
  return first.x == second.x && first.y == second.y;
}

bool collinear_middle(core::Point previous, core::Point current,
                      core::Point next) {
  const double ax = current.x - previous.x, ay = current.y - previous.y;
  const double bx = next.x - current.x, by = next.y - current.y;
  const double cross = ax * by - ay * bx;
  const double scale = std::abs(ax * by) + std::abs(ay * bx) + 1.0;
  const double tolerance = std::numeric_limits<double>::epsilon() * 64.0 * scale;
  return std::abs(cross) <= tolerance && ax * bx + ay * by >= -tolerance;
}

void simplify(std::vector<ContourSample>& contour) {
  std::vector<ContourSample> points;
  for (const auto& sample : contour)
    if (points.empty() || !same_point(points.back().point, sample.point))
      points.push_back(sample);
  if (points.size() > 1 && same_point(points.front().point, points.back().point))
    points.pop_back();
  bool changed = true;
  while (changed && points.size() >= 3) {
    changed = false;
    std::vector<ContourSample> kept;
    kept.reserve(points.size());
    for (std::size_t index = 0; index < points.size(); ++index) {
      if (collinear_middle(points[(index + points.size() - 1) % points.size()].point,
                           points[index].point,
                           points[(index + 1) % points.size()].point)) {
        changed = true;
      } else {
        kept.push_back(points[index]);
      }
    }
    points = std::move(kept);
  }
  contour = std::move(points);
}

double signed_area(const std::vector<ContourSample>& points) {
  double area{};
  for (std::size_t index = 0; index < points.size(); ++index) {
    const auto a = points[index].point;
    const auto b = points[(index + 1) % points.size()].point;
    area += a.x * b.y - a.y * b.x;
  }
  return area * 0.5;
}

bool contains(const std::vector<ContourSample>& points, core::Point value) {
  bool inside{};
  for (std::size_t index = 0, previous = points.size() - 1;
       index < points.size(); previous = index++) {
    const auto current = points[index].point;
    const auto before = points[previous].point;
    if ((current.y > value.y) != (before.y > value.y) &&
        value.x < (before.x - current.x) * (value.y - current.y) /
                      (before.y - current.y) + current.x)
      inside = !inside;
  }
  return inside;
}

bool point_less(core::Point first, core::Point second) {
  return first.x != second.x ? first.x < second.x : first.y < second.y;
}

void canonicalize(std::vector<std::vector<ContourSample>>& contours) {
  for (auto& contour : contours) simplify(contour);
  std::erase_if(contours, [](const auto& contour) { return contour.size() < 3; });
  struct Entry final { std::vector<ContourSample> points; std::size_t depth{}; };
  std::vector<Entry> entries;
  entries.reserve(contours.size());
  // Classify nesting before moving any contour out of the source collection.
  std::vector<std::size_t> depths(contours.size());
  for (std::size_t index = 0; index < contours.size(); ++index) {
    for (std::size_t candidate = 0; candidate < contours.size(); ++candidate)
      if (candidate != index && contains(contours[candidate], contours[index].front().point))
        ++depths[index];
  }
  for (std::size_t index = 0; index < contours.size(); ++index) {
    const auto depth = depths[index];
    auto points = std::move(contours[index]);
    const double area = signed_area(points);
    if (area == 0.0 || !std::isfinite(area)) continue;
    if ((area > 0.0) != (depth % 2 == 0)) std::ranges::reverse(points);
    const auto seam = std::min_element(points.begin(), points.end(),
        [](const auto& first, const auto& second) {
          return point_less(first.point, second.point);
        });
    std::rotate(points.begin(), seam, points.end());
    entries.push_back({std::move(points), depth});
  }
  std::ranges::sort(entries, [](const Entry& first, const Entry& second) {
    if (first.depth != second.depth) return first.depth < second.depth;
    return std::lexicographical_compare(
        first.points.begin(), first.points.end(), second.points.begin(), second.points.end(),
        [](const auto& a, const auto& b) { return point_less(a.point, b.point); });
  });
  contours.clear();
  for (auto& entry : entries) contours.push_back(std::move(entry.points));
}

std::optional<core::Point> unit(core::Point from, core::Point to) {
  const double x = to.x - from.x, y = to.y - from.y;
  const double magnitude = std::hypot(x, y);
  if (!(magnitude > 0.0) || !std::isfinite(magnitude)) return std::nullopt;
  return core::Point{x / magnitude, y / magnitude};
}

std::vector<std::optional<core::Point>> smooth_tangents(
    const std::vector<ContourSample>& contour) {
  std::vector<std::optional<core::Point>> result;
  result.reserve(contour.size());
  for (std::size_t index = 0; index < contour.size(); ++index) {
    const auto incoming = unit(contour[(index + contour.size() - 1) % contour.size()].point,
                               contour[index].point);
    const auto outgoing = unit(contour[index].point,
                               contour[(index + 1) % contour.size()].point);
    if (!incoming || !outgoing ||
        incoming->x * outgoing->x + incoming->y * outgoing->y <= 0.25) {
      result.push_back(std::nullopt);
      continue;
    }
    const double x = incoming->x + outgoing->x;
    const double y = incoming->y + outgoing->y;
    const double magnitude = std::hypot(x, y);
    if (magnitude == 0.0) {
      result.push_back(std::nullopt);
      continue;
    }
    const core::Point chord{x / magnitude, y / magnitude};
    if (!contour[index].tangent) {
      result.push_back(chord);
      continue;
    }
    auto tangent = *contour[index].tangent;
    double alignment = tangent.x * chord.x + tangent.y * chord.y;
    if (alignment < 0.0) {
      tangent = {-tangent.x, -tangent.y};
      alignment = -alignment;
    }
    result.push_back(alignment >= 0.5
        ? std::optional<core::Point>{tangent}
        : std::optional<core::Point>{chord});
  }
  return result;
}

core::Point smooth_control(core::Point anchor,
                           const std::optional<core::Point>& tangent,
                           core::Point chord, double chord_length,
                           double cell_size, double direction) {
  if (!tangent || chord_length == 0.0)
    return {anchor.x + direction * chord.x / 3.0,
            anchor.y + direction * chord.y / 3.0};
  const core::Point chord_unit{chord.x / chord_length, chord.y / chord_length};
  const double projection = tangent->x * chord_unit.x + tangent->y * chord_unit.y;
  if (projection <= 0.0)
    return {anchor.x + direction * chord.x / 3.0,
            anchor.y + direction * chord.y / 3.0};
  const double perpendicular = std::abs(
      tangent->x * chord_unit.y - tangent->y * chord_unit.x);
  double handle = std::min({chord_length / (3.0 * projection),
                            chord_length * 0.45 / projection,
                            cell_size * 0.5});
  if (perpendicular > 0.0)
    handle = std::min(handle, cell_size * 0.3 / perpendicular);
  return {anchor.x + direction * tangent->x * handle,
          anchor.y + direction * tangent->y * handle};
}

using point_math::update_bounds;

}  // namespace

std::vector<std::vector<ContourSample>> marching_contours(
    const Grid& grid, const SampledGrid& sampled) {
  std::map<VertexKey, std::size_t> cache;
  std::vector<Vertex> vertices;
  std::vector<Edge> edges;
  for (std::size_t row = 0; row + 1 < grid.height; ++row) {
    for (std::size_t column = 0; column + 1 < grid.width; ++column) {
      const auto cell = row * (grid.width - 1) + column;
      if (!sampled.active_cells[cell]) continue;
      const std::array<double, 4> corners{
          sampled.values[row * grid.width + column],
          sampled.values[row * grid.width + column + 1],
          sampled.values[(row + 1) * grid.width + column + 1],
          sampled.values[(row + 1) * grid.width + column]};
      if (std::ranges::any_of(corners, [](double value) { return !std::isfinite(value); }))
        throw std::runtime_error("incomplete SDF contour samples");
      int mask{};
      for (int index = 0; index < 4; ++index)
        if (corners[index] < 0.0) mask |= 1 << index;
      for (const auto& [first_edge, second_edge] : edge_pairs(mask, corners)) {
        const auto first = edge_vertex(first_edge, column, row, grid,
                                       corners, cache, vertices);
        const auto second = edge_vertex(second_edge, column, row, grid,
                                        corners, cache, vertices);
        if (first != second) edges.push_back({first, second});
      }
    }
  }
  std::vector<std::vector<std::size_t>> adjacency(vertices.size());
  for (std::size_t index = 0; index < edges.size(); ++index) {
    adjacency[edges[index].first].push_back(index);
    adjacency[edges[index].second].push_back(index);
  }
  if (std::ranges::any_of(adjacency,
          [](const auto& incident) { return !incident.empty() && incident.size() != 2; }))
    throw std::runtime_error("open SDF contour");

  std::vector<unsigned char> visited(edges.size());
  std::vector<std::vector<ContourSample>> contours;
  for (std::size_t initial = 0; initial < edges.size(); ++initial) {
    if (visited[initial]) continue;
    const auto start = std::min(edges[initial].first, edges[initial].second,
        [&](std::size_t first, std::size_t second) {
          return vertices[first].key < vertices[second].key;
        });
    std::vector<ContourSample> contour;
    std::size_t vertex = start;
    std::size_t edge = initial;
    bool complete{};
    for (std::size_t step = 0; step <= edges.size(); ++step) {
      if (visited[edge]) throw std::runtime_error("revisited SDF edge");
      visited[edge] = 1;
      contour.push_back(vertices[vertex].sample);
      vertex = edges[edge].first == vertex ? edges[edge].second : edges[edge].first;
      if (vertex == start) { complete = true; break; }
      const auto& incident = adjacency[vertex];
      edge = incident[0] == edge ? incident[1] : incident[0];
    }
    if (!complete) throw std::runtime_error("unclosed SDF contour");
    contours.push_back(std::move(contour));
  }
  canonicalize(contours);
  return contours;
}

GenerateResult contours_to_result(std::vector<std::vector<ContourSample>> contours,
                                  double cell_size,
                                  std::size_t max_output_segments) {
  GenerateResult result;
  std::size_t segment_count{};
  for (const auto& contour : contours) segment_count += contour.size();
  if (segment_count > max_output_segments) {
    result.overflow = true;
    return result;
  }
  // Hole winding only subtracts fill when all boundaries share one compound path.
  core::CanonicalPath path;
  path.fill_rule = core::FillRule::non_zero;
  for (const auto& contour : contours) {
    if (contour.size() < 3) continue;
    const auto tangents = smooth_tangents(contour);
    path.elements.push_back({core::PathVerb::move, {{contour.front().point, {}, {}}}});
    for (std::size_t index = 0; index < contour.size(); ++index) {
      const auto start = contour[index].point;
      const auto end = contour[(index + 1) % contour.size()].point;
      const core::Point chord{end.x - start.x, end.y - start.y};
      const double chord_length = std::hypot(chord.x, chord.y);
      const auto control1 = smooth_control(start, tangents[index], chord,
                                           chord_length, cell_size, 1.0);
      const auto control2 = smooth_control(end,
          tangents[(index + 1) % contour.size()], chord,
          chord_length, cell_size, -1.0);
      path.elements.push_back({core::PathVerb::cubic,
                               {{control1, control2, end}}});
    }
    path.elements.push_back({core::PathVerb::close, {}});
  }
  if (!path.elements.empty()) {
    update_bounds(path);
    result.paths.push_back({std::move(path), GenerateRole::primary});
  }
  return result;
}

}  // namespace vecto::geometry::sdf_detail
