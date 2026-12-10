#include "vecto/core/live_paint.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>

// Live Paint faces (docs/features/fill.md section 6): a planar arrangement of the
// sources' flattened centerlines in which every half-edge remembers the curve
// element it came from, so faces can be recognized again after the lines move.
namespace vecto::core {
namespace {
constexpr std::size_t kMaximumPieces = 60000, kMaximumFaces = 8192;

struct Piece {
  Point a, b;
  int label{-1};  // index into labels; -1 for a gap bridge
};
struct Label {
  std::uint32_t source{}, element{};
};
// One flattened subpath: its pieces with their arc-length range, for gap search.
struct Subpath {
  std::size_t first{}, end{};
  std::vector<double> start;  // arc length at each piece start, plus the total
  bool closed{};
};

Point affine(const AffineTransform& m, Point p) noexcept {
  return {m.a * p.x + m.c * p.y + m.tx, m.b * p.x + m.d * p.y + m.ty};
}
Point lerp(Point a, Point b, double t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }
double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }
Point minus(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
double length(Point a) noexcept { return std::hypot(a.x, a.y); }
double line_distance_squared(Point p, Point a, Point b) noexcept {
  const auto d = minus(b, a);
  const auto offset = minus(p, a);
  const double l2 = d.x * d.x + d.y * d.y;
  const double t = l2 > 0.0
      ? std::clamp((offset.x * d.x + offset.y * d.y) / l2, 0.0, 1.0)
      : 0.0;
  const Point residual{offset.x - t * d.x, offset.y - t * d.y};
  return residual.x * residual.x + residual.y * residual.y;
}

void flatten_cubic(Point p0, Point p1, Point p2, Point p3, std::vector<Point>& out, double tolerance, int depth = 0) {
  if (depth >= 16 || (line_distance_squared(p1, p0, p3) <= tolerance * tolerance &&
                      line_distance_squared(p2, p0, p3) <= tolerance * tolerance)) {
    out.push_back(p3);
    return;
  }
  const auto p01 = lerp(p0, p1, .5), p12 = lerp(p1, p2, .5), p23 = lerp(p2, p3, .5);
  const auto p012 = lerp(p01, p12, .5), p123 = lerp(p12, p23, .5), p0123 = lerp(p012, p123, .5);
  flatten_cubic(p0, p01, p012, p0123, out, tolerance, depth + 1);
  flatten_cubic(p0123, p123, p23, p3, out, tolerance, depth + 1);
}

Point closest_on(Point p, Point a, Point b, double* along = nullptr) noexcept {
  const auto d = minus(b, a);
  const double l2 = d.x * d.x + d.y * d.y;
  const double t = l2 > 0 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / l2, 0.0, 1.0) : 0.0;
  if (along) *along = t;
  return lerp(a, b, t);
}

double signed_area(const std::vector<Point>& ring) noexcept {
  double area = 0;
  for (std::size_t i = 0, n = ring.size(); i < n; ++i) area += cross(ring[i], ring[(i + 1) % n]);
  return area * .5;
}

bool inside(const std::vector<Point>& ring, Point p) noexcept {
  bool in = false;
  for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
    if ((ring[i].y > p.y) != (ring[j].y > p.y) &&
        p.x < (ring[j].x - ring[i].x) * (p.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x)
      in = !in;
  return in;
}

std::vector<std::vector<Point>> rings_of(const CanonicalPath& path) {
  std::vector<std::vector<Point>> rings;
  for (const auto& element : path.elements) {
    if (element.verb == PathVerb::move) rings.push_back({element.points[0]});
    else if (element.verb == PathVerb::line && !rings.empty()) rings.back().push_back(element.points[0]);
  }
  return rings;
}

bool face_contains(const LivePaintFace& face, Point p) {
  bool in = false;
  for (const auto& ring : rings_of(*face.path))
    if (ring.size() >= 3 && inside(ring, p)) in = !in;
  return in;
}

int find(std::vector<int>& parent, int i) {
  while (parent[std::size_t(i)] != i) i = parent[std::size_t(i)] = parent[std::size_t(parent[std::size_t(i)])];
  return i;
}
}  // namespace

std::size_t LivePaintSourceHash::operator()(const LivePaintSource& source) const noexcept {
  std::size_t hash = std::hash<Uuid>{}(source.id);
  const auto append = [&](std::size_t value) {
    hash ^= value + 0x9e3779b9U + (hash << 6) + (hash >> 2);
  };
  append(std::hash<const CanonicalPath*>{}(source.path.get()));
  for (const double value : {source.to_group.a, source.to_group.b, source.to_group.c,
                            source.to_group.d, source.to_group.tx, source.to_group.ty})
    append(std::hash<double>{}(value));
  return hash;
}

LivePaintFaces live_paint_faces(std::span<const LivePaintSource> sources, double gap, double tolerance) {
  LivePaintFaces result;
  std::vector<Piece> pieces;
  std::vector<Label> labels;
  std::vector<Subpath> subpaths;
  // 1. Flatten every source into labelled pieces, one subpath at a time.
  for (std::uint32_t s = 0; s < sources.size(); ++s) {
    if (!sources[s].path) continue;
    const auto& m = sources[s].to_group;
    Point current{}, origin{};
    bool active = false;
    const auto begin_subpath = [&] {
      if (!subpaths.empty() && subpaths.back().end == 0) subpaths.back().end = pieces.size();
      subpaths.push_back({pieces.size(), 0, {0.0}, false});
    };
    const auto close_subpath = [&] {
      if (!subpaths.empty() && subpaths.back().end == 0) subpaths.back().end = pieces.size();
    };
    const auto append = [&](Point a, Point b, std::uint32_t element) {
      if (a == b) return;
      if (labels.empty() || labels.back().source != s || labels.back().element != element) labels.push_back({s, element});
      pieces.push_back({a, b, int(labels.size() - 1)});
      auto& sub = subpaths.back();
      sub.start.push_back(sub.start.back() + length(minus(b, a)));
    };
    const auto& elements = sources[s].path->elements;
    for (std::uint32_t e = 0; e < elements.size(); ++e) {
      const auto& element = elements[e];
      switch (element.verb) {
        case PathVerb::move:
          close_subpath();
          begin_subpath();
          current = origin = affine(m, element.points[0]);
          active = true;
          break;
        case PathVerb::line: {
          if (!active) break;
          const auto next = affine(m, element.points[0]);
          append(current, next, e);
          current = next;
          break;
        }
        case PathVerb::quadratic: {
          if (!active) break;
          const auto q = affine(m, element.points[0]), end = affine(m, element.points[1]);
          std::vector<Point> points{current};
          flatten_cubic(current, lerp(current, q, 2.0 / 3), lerp(end, q, 2.0 / 3), end, points, tolerance);
          for (std::size_t i = 1; i < points.size(); ++i) append(points[i - 1], points[i], e);
          current = end;
          break;
        }
        case PathVerb::cubic: {
          if (!active) break;
          const auto end = affine(m, element.points[2]);
          std::vector<Point> points{current};
          flatten_cubic(current, affine(m, element.points[0]), affine(m, element.points[1]), end, points, tolerance);
          for (std::size_t i = 1; i < points.size(); ++i) append(points[i - 1], points[i], e);
          current = end;
          break;
        }
        case PathVerb::close:
          if (!active) break;
          append(current, origin, e);
          current = origin;
          subpaths.back().closed = true;
          break;
      }
      if (pieces.size() > kMaximumPieces) { result.message = "The line art is too detailed for Live Paint"; return result; }
    }
    close_subpath();
  }
  if (pieces.empty()) return result;
  // 2. Gap closing: each open line end within `gap` of another line, or of its
  // own line further than twice the gap along it, is bridged to its nearest point.
  if (gap > 0) {
    std::vector<Piece> bridges;
    for (std::size_t k = 0; k < subpaths.size(); ++k) {
      const auto& sub = subpaths[k];
      if (sub.closed || sub.end <= sub.first) continue;
      const double total = sub.start.back();
      for (const bool tail : {false, true}) {
        const Point end = tail ? pieces[sub.end - 1].b : pieces[sub.first].a;
        const double at = tail ? total : 0.0;
        double best = gap * gap;
        std::optional<Point> nearest;
        for (std::size_t other = 0; other < subpaths.size(); ++other) {
          const auto& candidate = subpaths[other];
          for (auto i = candidate.first; i < candidate.end; ++i) {
            if (other == k) {
              const double s0 = candidate.start[i - candidate.first], s1 = candidate.start[i - candidate.first + 1];
              if (std::max(0.0, std::max(s0 - at, at - s1)) < 2 * gap) continue;
            }
            const auto p = closest_on(end, pieces[i].a, pieces[i].b);
            const auto d = minus(p, end);
            const double d2 = d.x * d.x + d.y * d.y;
            if (d2 < best) { best = d2; nearest = p; }
          }
        }
        if (nearest && *nearest != end) bridges.push_back({end, *nearest, -1});
      }
    }
    pieces.insert(pieces.end(), bridges.begin(), bridges.end());
  }
  // 3. Split pieces at their intersections, found through a uniform grid.
  double left = pieces[0].a.x, right = left, top = pieces[0].a.y, bottom = top;
  for (const auto& p : pieces)
    for (const auto q : {p.a, p.b}) { left = std::min(left, q.x); right = std::max(right, q.x); top = std::min(top, q.y); bottom = std::max(bottom, q.y); }
  const double extent = std::max({right - left, bottom - top, 1e-9});
  const int cells = std::clamp(int(std::sqrt(double(pieces.size()))), 1, 512);
  const double cell = extent / cells;
  std::vector<std::vector<std::uint32_t>> grid(std::size_t(cells) * std::size_t(cells));
  const auto cell_of = [&](double v, double origin) { return std::clamp(int((v - origin) / cell), 0, cells - 1); };
  for (std::uint32_t i = 0; i < pieces.size(); ++i) {
    const auto& p = pieces[i];
    for (int y = cell_of(std::min(p.a.y, p.b.y), top); y <= cell_of(std::max(p.a.y, p.b.y), top); ++y)
      for (int x = cell_of(std::min(p.a.x, p.b.x), left); x <= cell_of(std::max(p.a.x, p.b.x), left); ++x)
        grid[std::size_t(y) * std::size_t(cells) + std::size_t(x)].push_back(i);
  }
  std::vector<std::vector<std::pair<double, Point>>> splits(pieces.size());
  std::vector<std::uint32_t> tested(pieces.size(), std::numeric_limits<std::uint32_t>::max());
  constexpr double kEps = 1e-9;
  for (std::uint32_t i = 0; i < pieces.size(); ++i) {
    const auto& p = pieces[i];
    for (int y = cell_of(std::min(p.a.y, p.b.y), top); y <= cell_of(std::max(p.a.y, p.b.y), top); ++y)
      for (int x = cell_of(std::min(p.a.x, p.b.x), left); x <= cell_of(std::max(p.a.x, p.b.x), left); ++x)
        for (const auto j : grid[std::size_t(y) * std::size_t(cells) + std::size_t(x)]) {
          if (j <= i || tested[j] == i) continue;
          tested[j] = i;
          const auto& q = pieces[j];
          const auto r = minus(p.b, p.a), s = minus(q.b, q.a);
          const double denominator = cross(r, s);
          const auto qp = minus(q.a, p.a);
          if (std::abs(denominator) < 1e-12 * (length(r) * length(s) + 1e-300)) {
            // Collinear overlap: each piece splits at the other's ends lying on it.
            if (std::abs(cross(qp, r)) > 1e-9 * extent * length(r)) continue;
            for (const auto& [from, to, other] : {std::tuple{&p, &splits[i], &q}, std::tuple{&q, &splits[j], &p}})
              for (const auto e : {other->a, other->b}) {
                double t{};
                const auto c = closest_on(e, from->a, from->b, &t);
                if (t > kEps && t < 1 - kEps && length(minus(c, e)) < 1e-9 * extent) to->push_back({t, e});
              }
            continue;
          }
          const double t = cross(qp, s) / denominator, u = cross(qp, r) / denominator;
          if (t < -kEps || t > 1 + kEps || u < -kEps || u > 1 + kEps) continue;
          const auto point = lerp(p.a, p.b, std::clamp(t, 0.0, 1.0));
          if (t > kEps && t < 1 - kEps) splits[i].push_back({t, point});
          if (u > kEps && u < 1 - kEps) splits[j].push_back({u, point});
          // A piece ending on the other's interior lands exactly on its split point.
          if (t <= kEps || t >= 1 - kEps) (t <= kEps ? pieces[i].a : pieces[i].b) = point;
          if (u <= kEps || u >= 1 - kEps) (u <= kEps ? pieces[j].a : pieces[j].b) = point;
        }
  }
  // 4. Vertices (merged on a fine grid) and unique edges.
  const double quantum = extent * 1e-7;
  std::map<std::pair<long long, long long>, int> vertex_index;
  std::vector<Point> vertices;
  const auto vertex = [&](Point p) {
    const std::pair key{std::llround((p.x - left) / quantum), std::llround((p.y - top) / quantum)};
    const auto [it, added] = vertex_index.try_emplace(key, int(vertices.size()));
    if (added) vertices.push_back(p);
    return it->second;
  };
  struct Edge { int u, v, label; };
  std::vector<Edge> edges;
  std::map<std::pair<int, int>, std::size_t> edge_index;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    auto& cuts = splits[i];
    std::ranges::sort(cuts, {}, &std::pair<double, Point>::first);
    Point previous = pieces[i].a;
    const auto add = [&](Point a, Point b) {
      const int u = vertex(a), v = vertex(b);
      if (u == v) return;
      if (edge_index.try_emplace({std::min(u, v), std::max(u, v)}, edges.size()).second) edges.push_back({u, v, pieces[i].label});
    };
    for (const auto& [t, point] : cuts) { add(previous, point); previous = point; }
    add(previous, pieces[i].b);
  }
  // 5. Half-edges: 2e is u->v, 2e+1 is v->u. Next follows the twin's clockwise
  // neighbor, so every bounded face is traced with a positive signed area.
  std::vector<std::vector<int>> outgoing(vertices.size());
  for (std::size_t e = 0; e < edges.size(); ++e) {
    outgoing[std::size_t(edges[e].u)].push_back(int(2 * e));
    outgoing[std::size_t(edges[e].v)].push_back(int(2 * e + 1));
  }
  const auto origin_of = [&](int h) { return h % 2 ? edges[std::size_t(h / 2)].v : edges[std::size_t(h / 2)].u; };
  const auto dest_of = [&](int h) { return h % 2 ? edges[std::size_t(h / 2)].u : edges[std::size_t(h / 2)].v; };
  std::vector<int> position(edges.size() * 2);
  for (auto& list : outgoing) {
    std::ranges::sort(list, {}, [&](int h) {
      const auto d = minus(vertices[std::size_t(dest_of(h))], vertices[std::size_t(origin_of(h))]);
      return std::atan2(d.y, d.x);
    });
    for (std::size_t k = 0; k < list.size(); ++k) position[std::size_t(list[k])] = int(k);
  }
  const auto next_of = [&](int h) {
    const int twin = h ^ 1;
    const auto& list = outgoing[std::size_t(dest_of(h))];
    return list[std::size_t((position[std::size_t(twin)] + int(list.size()) - 1) % int(list.size()))];
  };
  std::vector<int> parent(vertices.size());
  std::iota(parent.begin(), parent.end(), 0);
  for (const auto& e : edges) parent[std::size_t(find(parent, e.u))] = find(parent, e.v);
  struct Cycle { std::vector<int> halves; std::vector<Point> ring; double area{}; int component{}; };
  std::vector<Cycle> bounded, outer;
  std::vector<char> visited(edges.size() * 2);
  for (int h = 0; h < int(visited.size()); ++h) {
    if (visited[std::size_t(h)]) continue;
    Cycle cycle;
    for (int at = h; !visited[std::size_t(at)]; at = next_of(at)) {
      visited[std::size_t(at)] = 1;
      cycle.halves.push_back(at);
      cycle.ring.push_back(vertices[std::size_t(origin_of(at))]);
    }
    cycle.area = signed_area(cycle.ring);
    cycle.component = find(parent, origin_of(h));
    if (cycle.area > quantum * quantum) bounded.push_back(std::move(cycle));
    else if (cycle.area < 0) outer.push_back(std::move(cycle));
    if (bounded.size() > kMaximumFaces) { result.message = "The line art has too many areas for Live Paint"; return result; }
  }
  // 6. Each component's outer boundary is a hole of the smallest face around it.
  std::vector<std::vector<std::size_t>> holes(bounded.size());
  for (std::size_t o = 0; o < outer.size(); ++o) {
    std::optional<std::size_t> best;
    for (std::size_t f = 0; f < bounded.size(); ++f)
      if (bounded[f].component != outer[o].component && inside(bounded[f].ring, outer[o].ring.front()) &&
          (!best || bounded[f].area < bounded[*best].area))
        best = f;
    if (best) holes[*best].push_back(o);
  }
  const auto key_of = [&](int h) -> std::optional<LivePaintEdgeKey> {
    const auto label = edges[std::size_t(h / 2)].label;
    if (label < 0) return std::nullopt;
    // The face lies left of every half-edge; `reversed` when that is right of the source direction.
    const auto& l = labels[std::size_t(label)];
    return LivePaintEdgeKey{sources[l.source].id, l.element, (h % 2) != 0};
  };
  for (std::size_t f = 0; f < bounded.size(); ++f) {
    LivePaintFace face;
    auto path = std::make_shared<CanonicalPath>();
    path->fill_rule = FillRule::even_odd;
    double x0 = bounded[f].ring[0].x, x1 = x0, y0 = bounded[f].ring[0].y, y1 = y0;
    face.area = bounded[f].area;
    const auto add_ring = [&](const Cycle& cycle) {
      path->elements.push_back({PathVerb::move, {{cycle.ring.front(), {}, {}}}});
      for (std::size_t i = 1; i < cycle.ring.size(); ++i) path->elements.push_back({PathVerb::line, {{cycle.ring[i], {}, {}}}});
      path->elements.push_back({PathVerb::close, {}});
      for (const auto& p : cycle.ring) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
      for (const auto h : cycle.halves) if (const auto key = key_of(h)) face.boundary.push_back(*key);
    };
    add_ring(bounded[f]);
    for (const auto o : holes[f]) { add_ring(outer[o]); face.area += outer[o].area; }
    path->bounds = {x0, y0, x1 - x0, y1 - y0};
    face.path = std::move(path);
    std::ranges::sort(face.boundary);
    face.boundary.erase(std::unique(face.boundary.begin(), face.boundary.end()), face.boundary.end());
    result.faces.push_back(std::move(face));
  }
  return result;
}

std::optional<std::size_t> live_paint_face_at(const LivePaintFaces& faces, Point point) {
  std::optional<std::size_t> best;
  for (std::size_t f = 0; f < faces.faces.size(); ++f)
    if (face_contains(faces.faces[f], point) && (!best || faces.faces[f].area < faces.faces[*best].area)) best = f;
  return best;
}

std::vector<std::optional<std::size_t>> match_live_paint_fills(std::span<const LivePaintFillIntent> fills,
                                                               const LivePaintFaces& faces) {
  std::vector<std::optional<std::size_t>> result(faces.faces.size());
  for (std::size_t f = 0; f < faces.faces.size(); ++f) {
    const auto& boundary = faces.faces[f].boundary;
    double best_ratio = 0, best_area = 0;
    for (std::size_t k = 0; k < fills.size(); ++k) {
      const auto& keys = fills[k].boundary;
      if (keys.empty() || boundary.empty()) continue;
      std::size_t shared = 0;
      for (auto a = keys.begin(), b = boundary.begin(); a != keys.end() && b != boundary.end();) {
        if (*a < *b) ++a;
        else if (*b < *a) ++b;
        else { ++shared; ++a; ++b; }
      }
      if (2 * shared < std::min(keys.size(), boundary.size()) || shared == 0) continue;
      const double ratio = double(shared) / double(keys.size());
      if (!result[f] || ratio > best_ratio || (ratio == best_ratio && fills[k].area > best_area)) {
        result[f] = k;
        best_ratio = ratio;
        best_area = fills[k].area;
      }
    }
  }
  return result;
}

}  // namespace vecto::core
