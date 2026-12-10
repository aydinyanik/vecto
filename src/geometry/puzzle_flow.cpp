#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace vecto::geometry::puzzle_detail {
namespace {

using point_math::add;
using point_math::dot;
using point_math::length;
using point_math::mul;
using point_math::sub;

constexpr int kRelaxIterations = 60;
constexpr int kStrengthAttempts = 4;

// A ring with cumulative arc lengths, for sliding points along the boundary.
struct MeasuredRing final {
  const Polyline* points{};
  std::vector<double> cumulative;  // cumulative[k]: arc length at vertex k
  double total{};

  [[nodiscard]] Point at(double parameter) const {
    return point_at_length(*points, true, parameter);
  }
};

MeasuredRing measure(const Polyline& ring) {
  MeasuredRing measured;
  measured.points = &ring;
  measured.cumulative.reserve(ring.size() + 1);
  double total = 0.0;
  for (std::size_t index = 0; index < ring.size(); ++index) {
    measured.cumulative.push_back(total);
    total += length(sub(ring[(index + 1) % ring.size()], ring[index]));
  }
  measured.cumulative.push_back(total);
  measured.total = total;
  return measured;
}

// The parameter in [low, high] (unwrapped arc length) closest to `target`.
double nearest_parameter(const MeasuredRing& ring, double low, double high, Point target) {
  double best = std::clamp(0.5 * (low + high), low, high);
  double best_distance = std::numeric_limits<double>::infinity();
  const auto& points = *ring.points;
  const std::size_t count = points.size();
  for (const double shift : {-ring.total, 0.0, ring.total}) {
    const double from = std::max(low - shift, 0.0);
    const double to = std::min(high - shift, ring.total);
    if (from >= to) {
      continue;
    }
    auto segment = static_cast<std::size_t>(
        std::upper_bound(ring.cumulative.begin(), ring.cumulative.end(), from) -
        ring.cumulative.begin());
    segment = segment == 0 ? 0 : segment - 1;
    for (; segment < count && ring.cumulative[segment] < to; ++segment) {
      const double start = ring.cumulative[segment];
      const double span = ring.cumulative[segment + 1] - start;
      if (span <= 0.0) {
        continue;
      }
      const Point a = points[segment];
      const Point b = points[(segment + 1) % count];
      const Point direction = sub(b, a);
      double t = dot(sub(target, a), direction) / dot(direction, direction);
      const double t_low = std::max(0.0, (from - start) / span);
      const double t_high = std::min(1.0, (to - start) / span);
      t = std::clamp(t, t_low, t_high);
      const double distance = length(sub(point_math::lerp(a, b, t), target));
      if (distance < best_distance) {
        best_distance = distance;
        best = start + span * t + shift;
      }
    }
  }
  return best;
}

struct FlowNode final {
  std::uint32_t vertex{};
  Point original{};
  Point position{};
  std::vector<std::uint32_t> neighbors;
  bool boundary{};
  std::size_t ring{};
  double original_parameter{};
  double parameter{};
  double low{};
  double high{};
};

struct FlowGraph final {
  std::vector<FlowNode> nodes;
  std::vector<std::int32_t> node_of_vertex;
};

FlowGraph make_graph(const Arrangement& arrangement, const Region& layout,
                     const std::vector<MeasuredRing>& rings) {
  FlowGraph graph;
  graph.node_of_vertex.assign(arrangement.vertices.size(), -1);
  std::vector<bool> on_outline(arrangement.vertices.size(), false);
  for (const auto& edge : arrangement.edges) {
    if (edge.kind == EdgeKind::outline) {
      on_outline[edge.a] = true;
      on_outline[edge.b] = true;
    }
  }
  const auto node_of = [&](std::uint32_t vertex) {
    if (graph.node_of_vertex[vertex] < 0) {
      graph.node_of_vertex[vertex] = static_cast<std::int32_t>(graph.nodes.size());
      FlowNode node;
      node.vertex = vertex;
      node.original = arrangement.vertices[vertex];
      node.position = node.original;
      node.boundary = on_outline[vertex];
      graph.nodes.push_back(std::move(node));
    }
    return static_cast<std::uint32_t>(graph.node_of_vertex[vertex]);
  };
  for (const auto& edge : arrangement.edges) {
    if (edge.kind != EdgeKind::cut) {
      continue;
    }
    const auto a = node_of(edge.a);
    const auto b = node_of(edge.b);
    graph.nodes[a].neighbors.push_back(b);
    graph.nodes[b].neighbors.push_back(a);
  }
  // Boundary nodes slide only within their share of the gaps to the next nodes
  // along the same ring, so they keep their order.
  std::vector<std::vector<std::uint32_t>> by_ring(rings.size());
  for (std::uint32_t index = 0; index < graph.nodes.size(); ++index) {
    auto& node = graph.nodes[index];
    if (!node.boundary) {
      continue;
    }
    const auto nearest = nearest_on_region(layout, node.original);
    node.ring = nearest.ring;
    node.original_parameter = nearest.parameter;
    node.parameter = nearest.parameter;
    by_ring[nearest.ring].push_back(index);
  }
  for (std::size_t ring = 0; ring < rings.size(); ++ring) {
    auto& members = by_ring[ring];
    const double total = rings[ring].total;
    std::ranges::sort(members, {}, [&](std::uint32_t index) {
      return graph.nodes[index].original_parameter;
    });
    const std::size_t count = members.size();
    for (std::size_t at = 0; at < count; ++at) {
      auto& node = graph.nodes[members[at]];
      const double own = node.original_parameter;
      double previous = own - total * 0.5;
      double next = own + total * 0.5;
      if (count > 1) {
        previous = graph.nodes[members[(at + count - 1) % count]].original_parameter;
        next = graph.nodes[members[(at + 1) % count]].original_parameter;
        if (previous >= own) {
          previous -= total;
        }
        if (next <= own) {
          next += total;
        }
      }
      node.low = own - 0.45 * (own - previous);
      node.high = own + 0.45 * (next - own);
    }
  }
  return graph;
}

void relax(FlowGraph& graph, const std::vector<MeasuredRing>& rings) {
  std::vector<Point> next(graph.nodes.size());
  for (int iteration = 0; iteration < kRelaxIterations; ++iteration) {
    for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
      const auto& node = graph.nodes[index];
      next[index] = node.position;
      Point sum{};
      int count = 0;
      for (const auto neighbor : node.neighbors) {
        // A boundary node follows only interior neighbors, otherwise a short
        // chord across a corner would slide shut.
        if (node.boundary && graph.nodes[neighbor].boundary) {
          continue;
        }
        sum = add(sum, graph.nodes[neighbor].position);
        ++count;
      }
      if (count == 0) {
        continue;
      }
      const Point average = mul(sum, 1.0 / count);
      if (!node.boundary) {
        next[index] = average;
        continue;
      }
      const auto& ring = rings[node.ring];
      graph.nodes[index].parameter = nearest_parameter(ring, node.low, node.high, average);
      next[index] = ring.at(graph.nodes[index].parameter);
    }
    for (std::size_t index = 0; index < graph.nodes.size(); ++index) {
      graph.nodes[index].position = next[index];
    }
  }
}

Point blended(const FlowNode& node, const std::vector<MeasuredRing>& rings, double strength) {
  if (node.boundary) {
    const double parameter = std::lerp(node.original_parameter, node.parameter, strength);
    return rings[node.ring].at(parameter);
  }
  return point_math::lerp(node.original, node.position, strength);
}

struct Run final {
  std::uint64_t origin{};
  std::vector<std::uint32_t> nodes;
};

// Node sequences of every grid line, following its own cut edges.
std::vector<Run> line_runs(const Arrangement& arrangement, const FlowGraph& graph) {
  std::map<std::uint64_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>> by_origin;
  for (const auto& edge : arrangement.edges) {
    if (edge.kind == EdgeKind::cut) {
      by_origin[edge.origin].emplace_back(
          static_cast<std::uint32_t>(graph.node_of_vertex[edge.a]),
          static_cast<std::uint32_t>(graph.node_of_vertex[edge.b]));
    }
  }
  std::vector<Run> runs;
  for (const auto& [origin, edges] : by_origin) {
    std::map<std::uint32_t, std::vector<std::uint32_t>> adjacent;
    for (const auto& [a, b] : edges) {
      adjacent[a].push_back(b);
      adjacent[b].push_back(a);
    }
    std::map<std::uint32_t, bool> visited;
    for (const auto& [start, links] : adjacent) {
      if (links.size() != 1 || visited[start]) {
        continue;
      }
      std::vector<std::uint32_t> run{start};
      visited[start] = true;
      std::uint32_t previous = start;
      std::uint32_t current = links.front();
      while (true) {
        run.push_back(current);
        visited[current] = true;
        const auto& next = adjacent[current];
        if (next.size() != 2) {
          break;
        }
        const auto following = next[0] == previous ? next[1] : next[0];
        previous = current;
        current = following;
      }
      runs.push_back({origin, std::move(run)});
    }
  }
  return runs;
}

// Smooth curve through the run's nodes; tangents are limited by the shorter
// neighboring span so the curve cannot loop.
Polyline smooth_run(const std::vector<Point>& points, double tolerance, double reach) {
  const std::size_t count = points.size();
  std::vector<Point> tangents(count);
  for (std::size_t index = 0; index < count; ++index) {
    if (index == 0) {
      tangents[index] = sub(points[1], points[0]);
      continue;
    }
    if (index == count - 1) {
      tangents[index] = sub(points[index], points[index - 1]);
      continue;
    }
    const Point chord = sub(points[index + 1], points[index - 1]);
    const double chord_length = length(chord);
    const double shorter = std::min(length(sub(points[index], points[index - 1])),
                                    length(sub(points[index + 1], points[index])));
    tangents[index] = chord_length > 0.0 ? mul(chord, shorter / chord_length) : Point{};
  }
  Polyline curve;
  const Point first_direction = tangents.front();
  const double first_length = length(first_direction);
  curve.push_back(first_length > 0.0
                      ? sub(points.front(), mul(first_direction, reach / first_length))
                      : points.front());
  curve.push_back(points.front());
  for (std::size_t index = 0; index + 1 < count; ++index) {
    const Point c1 = add(points[index], mul(tangents[index], 1.0 / 3.0));
    const Point c2 = sub(points[index + 1], mul(tangents[index + 1], 1.0 / 3.0));
    append_cubic_points(points[index], c1, c2, points[index + 1], tolerance, curve);
  }
  const Point last_direction = tangents.back();
  const double last_length = length(last_direction);
  if (last_length > 0.0) {
    curve.push_back(add(points.back(), mul(last_direction, reach / last_length)));
  }
  return curve;
}

std::vector<ArrangementInput> outline_inputs(const Region& layout) {
  std::vector<ArrangementInput> inputs;
  for (std::size_t ring = 0; ring < layout.rings.size(); ++ring) {
    ArrangementInput input;
    input.contour = {layout.rings[ring], true};
    input.origin = make_origin(OriginTag::outline, ring);
    input.kind = EdgeKind::outline;
    inputs.push_back(std::move(input));
  }
  return inputs;
}

std::vector<Point> boundary_positions(const FlowGraph& graph,
                                      const std::vector<MeasuredRing>& rings, double strength) {
  std::vector<Point> ends;
  for (const auto& node : graph.nodes) {
    if (node.boundary) {
      ends.push_back(blended(node, rings, strength));
    }
  }
  return ends;
}

}  // namespace

FlowResult flow_curves(const LayoutFrame& frame, const core::PuzzleIntent& intent,
                       std::vector<ArrangementInput> lines) {
  FlowResult result;
  if (!frame.layout || frame.layout->empty() || lines.empty()) {
    result.curves = std::move(lines);
    return result;
  }
  const Region& layout = *frame.layout;
  auto inputs = outline_inputs(layout);
  for (const auto& line : lines) {
    auto copy = line;
    copy.clip = CutClip::region;
    inputs.push_back(std::move(copy));
  }
  const Arrangement grid = build_arrangement(inputs, layout, nullptr, frame.snap);
  std::vector<MeasuredRing> rings;
  rings.reserve(layout.rings.size());
  for (const auto& ring : layout.rings) {
    rings.push_back(measure(ring));
  }
  FlowGraph graph = make_graph(grid, layout, rings);
  relax(graph, rings);
  const auto runs = line_runs(grid, graph);
  const double reach = std::max(frame.tolerance, frame.snap * 1000.0);
  const std::size_t expected = grid.piece_count();
  double strength = intent.flow_strength;
  // A blend that makes curves cross changes the face count; halve it until the
  // layout keeps the grid's topology, else fall back to the straight grid.
  for (int attempt = 0; attempt < kStrengthAttempts && strength > 0.0; ++attempt) {
    std::vector<ArrangementInput> curves;
    for (const auto& run : runs) {
      if (run.nodes.size() < 2) {
        continue;
      }
      std::vector<Point> points;
      points.reserve(run.nodes.size());
      for (const auto node : run.nodes) {
        points.push_back(blended(graph.nodes[node], rings, strength));
      }
      ArrangementInput curve;
      curve.contour.points = smooth_run(points, frame.tolerance, reach);
      curve.origin = run.origin;
      curve.kind = EdgeKind::cut;
      curve.clip = frame.clip;
      curves.push_back(std::move(curve));
    }
    auto check = outline_inputs(layout);
    for (const auto& curve : curves) {
      auto copy = curve;
      copy.clip = CutClip::region;
      check.push_back(std::move(copy));
    }
    if (build_arrangement(check, layout, nullptr, frame.snap).piece_count() == expected) {
      result.curves = std::move(curves);
      result.boundary_ends = boundary_positions(graph, rings, strength);
      return result;
    }
    strength *= 0.5;
  }
  result.curves = std::move(lines);
  result.boundary_ends = boundary_positions(graph, rings, 0.0);
  return result;
}

}  // namespace vecto::geometry::puzzle_detail
