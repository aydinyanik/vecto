#include "puzzle_internal.hpp"

#include "point_math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>

namespace vecto::geometry::puzzle_detail {
namespace {

using point_math::cross;
using point_math::dot;
using point_math::length;
using point_math::sub;

struct Segment final {
  Point a{};
  Point b{};
  std::uint32_t input{};
};

struct Split final {
  double t{};
  Point point{};
};

// Merges points closer than `snap`, so crossings found from either segment and
// nearly coincident input vertices become one vertex.
class VertexIndex final {
 public:
  VertexIndex(double snap, std::vector<Point>& vertices)
      : snap_(snap), cell_(snap * 4.0), vertices_(vertices) {}

  std::uint32_t insert(Point point) {
    const auto x = cell(point.x);
    const auto y = cell(point.y);
    for (std::int64_t dx = -1; dx <= 1; ++dx) {
      for (std::int64_t dy = -1; dy <= 1; ++dy) {
        const auto found = cells_.find(key(x + dx, y + dy));
        if (found == cells_.end()) {
          continue;
        }
        for (const auto id : found->second) {
          if (length(sub(vertices_[id], point)) <= snap_) {
            return id;
          }
        }
      }
    }
    const auto id = static_cast<std::uint32_t>(vertices_.size());
    vertices_.push_back(point);
    cells_[key(x, y)].push_back(id);
    return id;
  }

 private:
  [[nodiscard]] std::int64_t cell(double value) const {
    return static_cast<std::int64_t>(std::floor(value / cell_));
  }
  [[nodiscard]] static std::uint64_t key(std::int64_t x, std::int64_t y) {
    return combine_hash(mix_hash(static_cast<std::uint64_t>(x)), static_cast<std::uint64_t>(y));
  }

  double snap_;
  double cell_;
  std::vector<Point>& vertices_;
  std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> cells_;
};

std::vector<Segment> collect_segments(std::span<const ArrangementInput> inputs) {
  std::vector<Segment> segments;
  for (std::uint32_t input = 0; input < inputs.size(); ++input) {
    const auto& contour = inputs[input].contour;
    const auto& points = contour.points;
    const std::size_t count = contour.closed ? points.size() : points.size() - 1;
    if (points.size() < 2) {
      continue;
    }
    for (std::size_t index = 0; index < count; ++index) {
      const Point a = points[index];
      const Point b = points[(index + 1) % points.size()];
      if (a.x != b.x || a.y != b.y) {
        segments.push_back({a, b, input});
      }
    }
  }
  return segments;
}

// Records where segments i and j meet: one shared point for a crossing, the
// overlapped endpoints for collinear segments.
void intersect(const Segment& first, const Segment& second, double snap,
               std::vector<Split>& first_splits, std::vector<Split>& second_splits) {
  const Point r = sub(first.b, first.a);
  const Point s = sub(second.b, second.a);
  const double r_length = length(r);
  const double s_length = length(s);
  const double denominator = cross(r, s);
  const Point offset = sub(second.a, first.a);
  if (std::abs(denominator) > 1e-12 * r_length * s_length) {
    const double t = cross(offset, s) / denominator;
    const double u = cross(offset, r) / denominator;
    const double t_slack = snap / r_length;
    const double u_slack = snap / s_length;
    if (t < -t_slack || t > 1.0 + t_slack || u < -u_slack || u > 1.0 + u_slack) {
      return;
    }
    const double clamped_t = std::clamp(t, 0.0, 1.0);
    const double clamped_u = std::clamp(u, 0.0, 1.0);
    Point point = point_math::lerp(first.a, first.b, clamped_t);
    // Endpoints stay exact so chains of one polyline keep their shared vertices.
    if (clamped_u == 0.0 || clamped_u == 1.0) {
      point = clamped_u == 0.0 ? second.a : second.b;
    }
    if (clamped_t == 0.0 || clamped_t == 1.0) {
      point = clamped_t == 0.0 ? first.a : first.b;
    }
    first_splits.push_back({clamped_t, point});
    second_splits.push_back({clamped_u, point});
    return;
  }
  // Parallel: only collinear overlaps split.
  if (std::abs(cross(r, offset)) / r_length > snap) {
    return;
  }
  const auto project = [](Point point, Point a, Point direction, double squared) {
    return dot(sub(point, a), direction) / squared;
  };
  const double r_squared = dot(r, r);
  const double s_squared = dot(s, s);
  for (const Point point : {second.a, second.b}) {
    const double t = project(point, first.a, r, r_squared);
    if (t > 0.0 && t < 1.0) {
      first_splits.push_back({t, point});
    }
  }
  for (const Point point : {first.a, first.b}) {
    const double u = project(point, second.a, s, s_squared);
    if (u > 0.0 && u < 1.0) {
      second_splits.push_back({u, point});
    }
  }
}

// Uniform-grid broad phase over segment bounds; each pair is tested once.
std::vector<std::vector<Split>> find_splits(const std::vector<Segment>& segments, double snap) {
  std::vector<std::vector<Split>> splits(segments.size());
  for (std::size_t index = 0; index < segments.size(); ++index) {
    splits[index].push_back({0.0, segments[index].a});
    splits[index].push_back({1.0, segments[index].b});
  }
  if (segments.size() < 2) {
    return splits;
  }
  core::Rect bounds{};
  bool first = true;
  for (const auto& segment : segments) {
    point_math::include_point(bounds, first, segment.a);
    point_math::include_point(bounds, first, segment.b);
  }
  const double cells_per_axis = std::clamp(
      std::ceil(std::sqrt(static_cast<double>(segments.size())) * 1.5), 1.0, 512.0);
  const double cell_width = std::max(bounds.width / cells_per_axis, snap * 8.0);
  const double cell_height = std::max(bounds.height / cells_per_axis, snap * 8.0);
  const auto columns = static_cast<std::int64_t>(std::ceil(bounds.width / cell_width)) + 1;
  const auto rows = static_cast<std::int64_t>(std::ceil(bounds.height / cell_height)) + 1;
  const auto column_of = [&](double x) {
    const double value = std::floor((x - bounds.x) / cell_width);
    return static_cast<std::int64_t>(std::clamp(value, 0.0, static_cast<double>(columns - 1)));
  };
  const auto row_of = [&](double y) {
    const double value = std::floor((y - bounds.y) / cell_height);
    return static_cast<std::int64_t>(std::clamp(value, 0.0, static_cast<double>(rows - 1)));
  };
  std::vector<std::vector<std::uint32_t>> cells(static_cast<std::size_t>(columns * rows));
  struct Span final {
    std::int64_t x0, x1, y0, y1;
  };
  std::vector<Span> spans(segments.size());
  for (std::uint32_t index = 0; index < segments.size(); ++index) {
    const auto& segment = segments[index];
    Span span{column_of(std::min(segment.a.x, segment.b.x) - snap),
              column_of(std::max(segment.a.x, segment.b.x) + snap),
              row_of(std::min(segment.a.y, segment.b.y) - snap),
              row_of(std::max(segment.a.y, segment.b.y) + snap)};
    spans[index] = span;
    for (auto y = span.y0; y <= span.y1; ++y) {
      for (auto x = span.x0; x <= span.x1; ++x) {
        cells[static_cast<std::size_t>(y * columns + x)].push_back(index);
      }
    }
  }
  std::vector<std::uint32_t> stamp(segments.size(), std::numeric_limits<std::uint32_t>::max());
  for (std::uint32_t index = 0; index < segments.size(); ++index) {
    const auto& span = spans[index];
    const auto& segment = segments[index];
    const core::Rect box{std::min(segment.a.x, segment.b.x), std::min(segment.a.y, segment.b.y),
                         std::abs(segment.b.x - segment.a.x), std::abs(segment.b.y - segment.a.y)};
    for (auto y = span.y0; y <= span.y1; ++y) {
      for (auto x = span.x0; x <= span.x1; ++x) {
        for (const auto other : cells[static_cast<std::size_t>(y * columns + x)]) {
          if (other <= index || stamp[other] == index) {
            continue;
          }
          stamp[other] = index;
          const auto& candidate = segments[other];
          const core::Rect other_box{std::min(candidate.a.x, candidate.b.x),
                                     std::min(candidate.a.y, candidate.b.y),
                                     std::abs(candidate.b.x - candidate.a.x),
                                     std::abs(candidate.b.y - candidate.a.y)};
          if (rects_overlap(box, other_box, snap)) {
            intersect(segment, candidate, snap, splits[index], splits[other]);
          }
        }
      }
    }
  }
  return splits;
}

struct RawEdge final {
  std::uint32_t a{};
  std::uint32_t b{};
  std::uint64_t origin{};
  EdgeKind kind{EdgeKind::cut};
  CutClip clip{CutClip::inner};
  bool keep{true};
};

std::vector<RawEdge> split_edges(std::span<const ArrangementInput> inputs,
                                 const std::vector<Segment>& segments,
                                 std::vector<std::vector<Split>>& splits, VertexIndex& index) {
  std::vector<RawEdge> edges;
  std::unordered_map<std::uint64_t, std::uint32_t> by_pair;
  for (std::size_t segment = 0; segment < segments.size(); ++segment) {
    auto& points = splits[segment];
    std::ranges::sort(points, {}, &Split::t);
    const auto& input = inputs[segments[segment].input];
    std::uint32_t previous = index.insert(points.front().point);
    for (std::size_t at = 1; at < points.size(); ++at) {
      const std::uint32_t current = index.insert(points[at].point);
      if (current == previous) {
        continue;
      }
      const auto low = std::min(previous, current);
      const auto high = std::max(previous, current);
      const std::uint64_t pair = (std::uint64_t{low} << 32U) | high;
      const auto found = by_pair.find(pair);
      if (found == by_pair.end()) {
        by_pair.emplace(pair, static_cast<std::uint32_t>(edges.size()));
        edges.push_back({previous, current, input.origin, input.kind, input.clip, true});
      } else {
        // Coincident edges merge: the outline wins, the lowest origin keeps identity.
        auto& edge = edges[found->second];
        if (input.kind == EdgeKind::outline) {
          edge.kind = EdgeKind::outline;
        }
        if (input.clip == CutClip::region) {
          edge.clip = CutClip::region;
        }
        edge.origin = std::min(edge.origin, input.origin);
      }
      previous = current;
    }
  }
  return edges;
}

void clip_and_prune(std::vector<RawEdge>& edges, const std::vector<Point>& vertices,
                    const Region& region, const Region* inner) {
  for (auto& edge : edges) {
    if (edge.kind == EdgeKind::outline) {
      continue;
    }
    const Point middle = point_math::midpoint(vertices[edge.a], vertices[edge.b]);
    if (!region_contains(region, middle)) {
      edge.keep = false;
    } else if (edge.clip == CutClip::inner && (!inner || !region_contains(*inner, middle))) {
      edge.keep = false;
    }
  }
  // Cut ends that stop inside a piece do not separate anything.
  std::vector<std::uint32_t> degree(vertices.size(), 0);
  std::vector<std::vector<std::uint32_t>> incident(vertices.size());
  for (std::uint32_t index = 0; index < edges.size(); ++index) {
    const auto& edge = edges[index];
    if (!edge.keep) {
      continue;
    }
    ++degree[edge.a];
    ++degree[edge.b];
    incident[edge.a].push_back(index);
    incident[edge.b].push_back(index);
  }
  std::vector<std::uint32_t> pending;
  for (std::uint32_t vertex = 0; vertex < vertices.size(); ++vertex) {
    if (degree[vertex] == 1) {
      pending.push_back(vertex);
    }
  }
  while (!pending.empty()) {
    const auto vertex = pending.back();
    pending.pop_back();
    if (degree[vertex] != 1) {
      continue;
    }
    for (const auto index : incident[vertex]) {
      auto& edge = edges[index];
      if (!edge.keep || edge.kind == EdgeKind::outline) {
        continue;
      }
      edge.keep = false;
      const auto other = edge.a == vertex ? edge.b : edge.a;
      --degree[vertex];
      --degree[other];
      if (degree[other] == 1) {
        pending.push_back(other);
      }
      break;
    }
  }
}

void link_half_edges(Arrangement& arrangement) {
  const auto& vertices = arrangement.vertices;
  std::vector<std::vector<std::uint32_t>> outgoing(vertices.size());
  for (std::uint32_t half = 0; half < arrangement.edges.size() * 2; ++half) {
    outgoing[arrangement.tail(half)].push_back(half);
  }
  std::vector<std::uint32_t> rank(arrangement.edges.size() * 2, 0);
  for (std::uint32_t vertex = 0; vertex < vertices.size(); ++vertex) {
    auto& list = outgoing[vertex];
    const auto angle = [&](std::uint32_t half) {
      const Point d = sub(vertices[arrangement.head(half)], vertices[vertex]);
      return std::atan2(d.y, d.x);
    };
    std::ranges::sort(list, [&](std::uint32_t left, std::uint32_t right) {
      const double a = angle(left);
      const double b = angle(right);
      return a != b ? a < b : left < right;
    });
    for (std::uint32_t at = 0; at < list.size(); ++at) {
      rank[list[at]] = at;
    }
  }
  arrangement.next.assign(arrangement.edges.size() * 2, 0);
  for (std::uint32_t half = 0; half < arrangement.next.size(); ++half) {
    const auto twin = half ^ 1U;
    const auto& list = outgoing[arrangement.head(half)];
    const auto at = rank[twin];
    arrangement.next[half] = list[(at + list.size() - 1) % list.size()];
  }
}

std::uint32_t find_root(std::vector<std::uint32_t>& parent, std::uint32_t value) {
  while (parent[value] != value) {
    parent[value] = parent[parent[value]];
    value = parent[value];
  }
  return value;
}

Polyline cycle_points(const Arrangement& arrangement, std::uint32_t first) {
  Polyline points;
  std::uint32_t half = first;
  do {
    points.push_back(arrangement.vertices[arrangement.tail(half)]);
    half = arrangement.next[half];
  } while (half != first);
  return points;
}

// Whether the face lies inside the region: a cut edge always does (cut edges are
// kept only inside the region); otherwise a point just inside the face is tested.
bool face_inside(const Arrangement& arrangement, const Arrangement::Face& face,
                 const Region& region, double snap) {
  for (const auto first : face.cycles) {
    std::uint32_t half = first;
    do {
      if (arrangement.edges[half / 2].kind == EdgeKind::cut) {
        return true;
      }
      half = arrangement.next[half];
    } while (half != first);
  }
  return region_contains(region, face_probe(arrangement, face, snap));
}

void trace_faces(Arrangement& arrangement, const Region& region, double snap) {
  const auto half_count = static_cast<std::uint32_t>(arrangement.next.size());
  std::vector<std::int32_t> cycle_of(half_count, -1);
  std::vector<std::uint32_t> cycle_start;
  std::vector<double> cycle_area;
  for (std::uint32_t half = 0; half < half_count; ++half) {
    if (cycle_of[half] >= 0) {
      continue;
    }
    const auto cycle = static_cast<std::int32_t>(cycle_start.size());
    cycle_start.push_back(half);
    std::uint32_t at = half;
    do {
      cycle_of[at] = cycle;
      at = arrangement.next[at];
    } while (at != half);
    cycle_area.push_back(signed_area(cycle_points(arrangement, half)));
  }
  std::vector<std::uint32_t> parent(arrangement.vertices.size());
  std::iota(parent.begin(), parent.end(), 0U);
  for (const auto& edge : arrangement.edges) {
    parent[find_root(parent, edge.a)] = find_root(parent, edge.b);
  }
  const double extent = std::max(region.bounds.width, region.bounds.height);
  const double minimum_area = extent * extent * 1e-14;
  std::vector<std::int32_t> face_of_cycle(cycle_start.size(), -1);
  std::vector<Polyline> face_rings;
  for (std::size_t cycle = 0; cycle < cycle_start.size(); ++cycle) {
    if (cycle_area[cycle] > minimum_area) {
      face_of_cycle[cycle] = static_cast<std::int32_t>(arrangement.faces.size());
      Arrangement::Face face;
      face.cycles.push_back(cycle_start[cycle]);
      arrangement.faces.push_back(std::move(face));
      face_rings.push_back(cycle_points(arrangement, cycle_start[cycle]));
    }
  }
  std::vector<core::Rect> face_bounds;
  for (const auto& ring : face_rings) {
    face_bounds.push_back(points_bounds(ring));
  }
  // Clockwise cycles bound a separate component from outside; they become holes
  // of the smallest face of another component that contains them.
  for (std::size_t cycle = 0; cycle < cycle_start.size(); ++cycle) {
    if (face_of_cycle[cycle] >= 0) {
      continue;
    }
    const auto first = cycle_start[cycle];
    const auto component = find_root(parent, arrangement.tail(first));
    const auto points = cycle_points(arrangement, first);
    const Point probe = points.front();
    std::int32_t best = -1;
    double best_area = std::numeric_limits<double>::infinity();
    for (std::size_t face = 0; face < arrangement.faces.size(); ++face) {
      const auto face_first = arrangement.faces[face].cycles.front();
      if (find_root(parent, arrangement.tail(face_first)) == component) {
        continue;
      }
      const double area = signed_area(face_rings[face]);
      const auto& box = face_bounds[face];
      if (area >= best_area || probe.x < box.x || probe.x > box.x + box.width ||
          probe.y < box.y || probe.y > box.y + box.height) {
        continue;
      }
      if (ring_contains(face_rings[face], probe)) {
        best = static_cast<std::int32_t>(face);
        best_area = area;
      }
    }
    if (best >= 0) {
      arrangement.faces[static_cast<std::size_t>(best)].cycles.push_back(first);
      face_of_cycle[cycle] = best;
    }
  }
  arrangement.face_of.assign(half_count, -1);
  for (std::uint32_t half = 0; half < half_count; ++half) {
    arrangement.face_of[half] = face_of_cycle[static_cast<std::size_t>(cycle_of[half])];
  }
  for (auto& face : arrangement.faces) {
    double area = 0.0;
    double x = 0.0;
    double y = 0.0;
    for (const auto first : face.cycles) {
      const auto points = cycle_points(arrangement, first);
      const double part = signed_area(points);
      const Point center = area_centroid(points);
      area += part;
      x += center.x * part;
      y += center.y * part;
    }
    face.area = area;
    face.centroid = area != 0.0 ? Point{x / area, y / area}
                                : area_centroid(cycle_points(arrangement, face.cycles.front()));
    face.piece = area > minimum_area && face_inside(arrangement, face, region, snap);
  }
}

}  // namespace

Point face_probe(const Arrangement& arrangement, const Arrangement::Face& face, double snap) {
  double longest = -1.0;
  std::uint32_t chosen = face.cycles.front();
  for (const auto first : face.cycles) {
    std::uint32_t half = first;
    do {
      const Point a = arrangement.vertices[arrangement.tail(half)];
      const Point b = arrangement.vertices[arrangement.head(half)];
      const double span = length(sub(b, a));
      if (span > longest) {
        longest = span;
        chosen = half;
      }
      half = arrangement.next[half];
    } while (half != first);
  }
  const Point a = arrangement.vertices[arrangement.tail(chosen)];
  const Point b = arrangement.vertices[arrangement.head(chosen)];
  const Point direction = sub(b, a);
  const double span = std::max(length(direction), 1e-300);
  const double inset = std::max(span * 1e-4, snap * 16.0);
  const Point left{-direction.y / span, direction.x / span};
  return point_math::add(point_math::midpoint(a, b), point_math::mul(left, inset));
}

std::size_t Arrangement::piece_count() const noexcept {
  return static_cast<std::size_t>(std::ranges::count_if(faces, &Face::piece));
}

Arrangement build_arrangement(std::span<const ArrangementInput> inputs, const Region& region,
                              const Region* inner, double snap) {
  Arrangement arrangement;
  const auto segments = collect_segments(inputs);
  if (segments.empty() || region.empty()) {
    return arrangement;
  }
  auto splits = find_splits(segments, snap);
  std::vector<Point> vertices;
  VertexIndex index(snap, vertices);
  auto raw = split_edges(inputs, segments, splits, index);
  clip_and_prune(raw, vertices, region, inner);
  arrangement.vertices = std::move(vertices);
  for (const auto& edge : raw) {
    if (edge.keep) {
      arrangement.edges.push_back({edge.a, edge.b, edge.origin, edge.kind});
    }
  }
  if (arrangement.edges.empty()) {
    return arrangement;
  }
  link_half_edges(arrangement);
  trace_faces(arrangement, region, snap);
  return arrangement;
}

void remove_edges(Arrangement& arrangement, const std::vector<bool>& removed,
                  const Region& region, double snap) {
  std::vector<RawEdge> raw;
  raw.reserve(arrangement.edges.size());
  for (std::size_t index = 0; index < arrangement.edges.size(); ++index) {
    const auto& edge = arrangement.edges[index];
    raw.push_back({edge.a, edge.b, edge.origin, edge.kind, CutClip::region, !removed[index]});
  }
  clip_and_prune(raw, arrangement.vertices, region, nullptr);
  arrangement.edges.clear();
  arrangement.next.clear();
  arrangement.face_of.clear();
  arrangement.faces.clear();
  for (const auto& edge : raw) {
    if (edge.keep) {
      arrangement.edges.push_back({edge.a, edge.b, edge.origin, edge.kind});
    }
  }
  if (arrangement.edges.empty()) {
    return;
  }
  link_half_edges(arrangement);
  trace_faces(arrangement, region, snap);
}

Chains build_chains(const Arrangement& arrangement) {
  Chains result;
  const auto half_count = static_cast<std::uint32_t>(arrangement.next.size());
  result.of_half.assign(half_count, {});
  std::vector<std::uint32_t> degree(arrangement.vertices.size(), 0);
  for (const auto& edge : arrangement.edges) {
    ++degree[edge.a];
    ++degree[edge.b];
  }
  std::vector<bool> assigned(half_count, false);
  const auto record = [&](std::vector<std::uint32_t> halves, bool closed) {
    const auto id = static_cast<std::uint32_t>(result.chains.size());
    Chain chain;
    chain.closed = closed;
    chain.left = arrangement.face_of[halves.front()];
    chain.right = arrangement.face_of[halves.front() ^ 1U];
    chain.origin = std::numeric_limits<std::uint64_t>::max();
    const auto count = static_cast<std::uint32_t>(halves.size());
    for (std::uint32_t at = 0; at < count; ++at) {
      const auto half = halves[at];
      const auto& edge = arrangement.edges[half / 2];
      chain.outline = chain.outline || edge.kind == EdgeKind::outline;
      chain.origin = std::min(chain.origin, edge.origin);
      assigned[half] = true;
      assigned[half ^ 1U] = true;
      result.of_half[half] = {id, true, at};
      result.of_half[half ^ 1U] = {id, false, count - 1 - at};
    }
    chain.halves = std::move(halves);
    result.chains.push_back(std::move(chain));
  };
  for (std::uint32_t half = 0; half < half_count; ++half) {
    if (assigned[half] || degree[arrangement.tail(half)] == 2) {
      continue;
    }
    std::vector<std::uint32_t> halves{half};
    std::uint32_t at = half;
    while (degree[arrangement.head(at)] == 2) {
      at = arrangement.next[at];
      halves.push_back(at);
    }
    record(std::move(halves), false);
  }
  for (std::uint32_t half = 0; half < half_count; ++half) {
    if (assigned[half]) {
      continue;
    }
    std::vector<std::uint32_t> halves{half};
    std::uint32_t at = arrangement.next[half];
    while (at != half) {
      halves.push_back(at);
      at = arrangement.next[at];
    }
    record(std::move(halves), true);
  }
  return result;
}

Polyline chain_points(const Arrangement& arrangement, const Chain& chain) {
  Polyline points;
  points.reserve(chain.halves.size() + 1);
  for (const auto half : chain.halves) {
    points.push_back(arrangement.vertices[arrangement.tail(half)]);
  }
  points.push_back(arrangement.vertices[arrangement.head(chain.halves.back())]);
  return points;
}

std::vector<ChainRef> cycle_chains(const Arrangement& arrangement, const Chains& chains,
                                   std::uint32_t first) {
  std::vector<ChainRef> result;
  std::uint32_t start = first;
  std::uint32_t at = first;
  do {
    if (chains.of_half[at].position == 0) {
      start = at;
      break;
    }
    at = arrangement.next[at];
  } while (at != first);
  at = start;
  do {
    const auto reference = chains.of_half[at];
    result.push_back(reference);
    const auto& chain = chains.chains[reference.chain];
    for (std::size_t step = 0; step < chain.halves.size(); ++step) {
      at = arrangement.next[at];
    }
  } while (at != start);
  return result;
}

}  // namespace vecto::geometry::puzzle_detail
