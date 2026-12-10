#include "puppet_mesh.hpp"

#include "../geometry/filled_region_triangulation.hpp"
#include "../geometry/point_math.hpp"
#include "vecto/core/puppet_intent.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <unordered_map>

namespace vecto::core {
namespace {
using geometry::point_math::incircle;
using geometry::point_math::orientation;
constexpr double kInfinity = std::numeric_limits<double>::infinity();
// Lattice nodes along the artwork's longest side.
constexpr double kCoverageCells = 384;
constexpr std::int32_t kNone = -1;

std::uint64_t mix(std::uint64_t value, std::uint64_t part) noexcept {
  value ^= part + 0x9E3779B97F4A7C15ULL + (value << 6) + (value >> 2);
  return value;
}
std::uint64_t mix(std::uint64_t value, double part) noexcept { return mix(value, std::bit_cast<std::uint64_t>(part)); }

// Squared distance to the nearest zero of f along one line (Felzenszwalb).
void distance_line(std::span<double> f, std::vector<double>& d, std::vector<std::int32_t>& v, std::vector<double>& z) {
  const auto n = std::int32_t(f.size());
  d.resize(f.size()), v.resize(f.size()), z.resize(f.size() + 1);
  std::int32_t k = 0;
  v[0] = 0, z[0] = -kInfinity, z[1] = kInfinity;
  for (std::int32_t q = 1; q < n; ++q) {
    double s = 0;
    while (true) {
      const auto r = v[std::size_t(k)];
      s = ((f[std::size_t(q)] + double(q) * q) - (f[std::size_t(r)] + double(r) * r)) / (2.0 * q - 2.0 * r);
      if (s <= z[std::size_t(k)] && k > 0) { --k; continue; }
      if (s <= z[std::size_t(k)]) s = z[std::size_t(k)];
      break;
    }
    ++k;
    v[std::size_t(k)] = q, z[std::size_t(k)] = s, z[std::size_t(k) + 1] = kInfinity;
  }
  k = 0;
  for (std::int32_t q = 0; q < n; ++q) {
    while (z[std::size_t(k) + 1] < q) ++k;
    const auto r = v[std::size_t(k)];
    d[std::size_t(q)] = double(q - r) * double(q - r) + f[std::size_t(r)];
  }
  std::copy(d.begin(), d.end(), f.begin());
}

// Euclidean distance, in cells, from every node to the nearest node where `source` holds.
std::vector<double> distance_field(const CoverageLattice& lattice, const std::vector<std::uint8_t>& covered, bool to_covered) {
  const auto w = std::size_t(lattice.columns), h = std::size_t(lattice.rows);
  constexpr double kFar = 1e20;
  std::vector<double> field(w * h);
  for (std::size_t i = 0; i < field.size(); ++i) field[i] = (covered[i] != 0) == to_covered ? 0 : kFar;
  std::vector<double> line, d, z;
  std::vector<std::int32_t> v;
  line.resize(h);
  for (std::size_t x = 0; x < w; ++x) {
    for (std::size_t y = 0; y < h; ++y) line[y] = field[y * w + x];
    distance_line(line, d, v, z);
    for (std::size_t y = 0; y < h; ++y) field[y * w + x] = line[y];
  }
  for (std::size_t y = 0; y < h; ++y) distance_line(std::span<double>{field.data() + y * w, w}, d, v, z);
  for (auto& value : field) value = std::sqrt(value);
  return field;
}

// Signed field: positive inside the mesh region (artwork grown by the expansion).
struct RegionField final {
  const CoverageLattice* lattice{};
  std::vector<double> values;
  [[nodiscard]] double at(Point p) const noexcept {
    const double fx = p.x / lattice->cell - double(lattice->i0), fy = p.y / lattice->cell - double(lattice->j0);
    const double x0 = std::floor(fx), y0 = std::floor(fy);
    const auto i = std::int64_t(x0), j = std::int64_t(y0);
    const auto value = [&](std::int64_t a, std::int64_t b) {
      if (a < 0 || b < 0 || a >= lattice->columns || b >= lattice->rows) return -1e9;
      return values[std::size_t(b) * std::size_t(lattice->columns) + std::size_t(a)];
    };
    const double tx = fx - x0, ty = fy - y0;
    return (value(i, j) * (1 - tx) + value(i + 1, j) * tx) * (1 - ty) +
           (value(i, j + 1) * (1 - tx) + value(i + 1, j + 1) * tx) * ty;
  }
};

// Closed iso-lines of the field at zero, sampled on a grid of spacing `step`.
std::vector<std::vector<Point>> region_outline(const RegionField& field, Rect area, double step) {
  const auto columns = std::int32_t(std::ceil(area.width / step)) + 3;
  const auto rows = std::int32_t(std::ceil(area.height / step)) + 3;
  const Point origin{area.x - step, area.y - step};
  std::vector<double> values(std::size_t(columns) * std::size_t(rows));
  const double snap = step * 1e-6;
  for (std::int32_t j = 0; j < rows; ++j)
    for (std::int32_t i = 0; i < columns; ++i) {
      double v = (i == 0 || j == 0 || i == columns - 1 || j == rows - 1)
          ? -1.0 : field.at({origin.x + i * step, origin.y + j * step});
      if (std::abs(v) < snap) v = snap;
      values[std::size_t(j) * std::size_t(columns) + std::size_t(i)] = v;
    }
  const auto node = [&](std::int32_t i, std::int32_t j) { return values[std::size_t(j) * std::size_t(columns) + std::size_t(i)]; };
  const auto position = [&](std::int32_t i, std::int32_t j) { return Point{origin.x + i * step, origin.y + j * step}; };
  // Edge ids: 2 * node + 0 to the right, + 1 downwards.
  const auto edge_id = [&](std::int32_t i, std::int32_t j, int down) {
    return (std::uint64_t(j) * std::uint64_t(columns) + std::uint64_t(i)) * 2 + std::uint64_t(down);
  };
  const auto crossing = [&](std::uint64_t id) {
    const auto at = id / 2;
    const auto i = std::int32_t(at % std::uint64_t(columns)), j = std::int32_t(at / std::uint64_t(columns));
    const auto i1 = id % 2 ? i : i + 1, j1 = id % 2 ? j + 1 : j;
    const double a = node(i, j), b = node(i1, j1);
    const double t = a / (a - b);
    const Point p = position(i, j), q = position(i1, j1);
    return Point{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
  };
  std::unordered_map<std::uint64_t, std::uint64_t> next;
  for (std::int32_t j = 0; j + 1 < rows; ++j)
    for (std::int32_t i = 0; i + 1 < columns; ++i) {
      const std::array<double, 4> v{node(i, j), node(i + 1, j), node(i + 1, j + 1), node(i, j + 1)};
      const std::array<bool, 4> in{v[0] > 0, v[1] > 0, v[2] > 0, v[3] > 0};
      const std::array<std::uint64_t, 4> edges{edge_id(i, j, 0), edge_id(i + 1, j, 1), edge_id(i, j + 1, 0),
                                               edge_id(i, j, 1)};
      int crossings = 0;
      for (int k = 0; k < 4; ++k) crossings += in[std::size_t(k)] != in[std::size_t((k + 1) % 4)];
      if (crossings == 0) continue;
      if (crossings == 2) {
        int leaving = -1, entering = -1;
        for (int k = 0; k < 4; ++k) {
          const bool a = in[std::size_t(k)], b = in[std::size_t((k + 1) % 4)];
          if (a && !b) leaving = k;
          if (!a && b) entering = k;
        }
        next[edges[std::size_t(leaving)]] = edges[std::size_t(entering)];
        continue;
      }
      const bool center = (v[0] + v[1] + v[2] + v[3]) > 0;
      for (int k = 0; k < 4; ++k)
        if (in[std::size_t(k)])
          next[edges[std::size_t(k)]] = edges[std::size_t(center ? (k + 1) % 4 : (k + 3) % 4)];
    }
  std::vector<std::vector<Point>> loops;
  std::unordered_map<std::uint64_t, bool> visited;
  visited.reserve(next.size());
  for (const auto& [start, unused] : next) {
    if (visited.contains(start)) continue;
    std::vector<Point> loop;
    auto at = start;
    for (std::size_t guard = 0; guard <= next.size(); ++guard) {
      visited.emplace(at, true);
      loop.push_back(crossing(at));
      const auto found = next.find(at);
      if (found == next.end()) { loop.clear(); break; }
      at = found->second;
      if (at == start) break;
    }
    if (loop.size() >= 3) loops.push_back(std::move(loop));
  }
  return loops;
}

double signed_area(const std::vector<Point>& loop) noexcept {
  double area = 0;
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const auto& a = loop[i];
    const auto& b = loop[(i + 1) % loop.size()];
    area += a.x * b.y - a.y * b.x;
  }
  return area * 0.5;
}

// Drops points closer than `merge` to the previous one and points on a straight run,
// then splits edges longer than `longest`.
std::vector<Point> clean_loop(const std::vector<Point>& loop, double merge, double longest) {
  std::vector<Point> kept;
  for (const auto& p : loop)
    if (kept.empty() || std::hypot(p.x - kept.back().x, p.y - kept.back().y) >= merge) kept.push_back(p);
  while (kept.size() > 3 && std::hypot(kept.front().x - kept.back().x, kept.front().y - kept.back().y) < merge)
    kept.pop_back();
  if (kept.size() < 3) return {};
  std::vector<Point> straight;
  for (std::size_t i = 0; i < kept.size(); ++i) {
    const auto& a = kept[(i + kept.size() - 1) % kept.size()];
    const auto& b = kept[i];
    const auto& c = kept[(i + 1) % kept.size()];
    const double length = std::hypot(c.x - a.x, c.y - a.y);
    if (std::abs(orientation(a, b, c)) > 1e-3 * merge * length) straight.push_back(b);
  }
  if (straight.size() < 3) return {};
  std::vector<Point> result;
  for (std::size_t i = 0; i < straight.size(); ++i) {
    const auto& a = straight[i];
    const auto& b = straight[(i + 1) % straight.size()];
    const auto pieces = std::max<std::size_t>(1, std::size_t(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / longest)));
    for (std::size_t k = 0; k < pieces; ++k) {
      const double t = double(k) / double(pieces);
      result.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
    }
  }
  return result;
}

// Incremental constrained Delaunay triangulation over an initial triangulation of
// the outline. Outline edges have no neighbour and are never flipped.
class Triangulation final {
public:
  struct Triangle final {
    std::array<std::uint32_t, 3> v{};
    std::array<std::int32_t, 3> n{kNone, kNone, kNone};
  };
  std::vector<Point> points;
  std::vector<Triangle> triangles;

  bool build(const std::vector<std::vector<Point>>& loops, std::stop_token stop) {
    std::vector<geometry::RegionRing> pieces;
    if (!geometry::triangulate_filled_rings(loops, FillRule::even_odd, pieces, stop)) return false;
    std::map<std::pair<double, double>, std::uint32_t> ids;
    const auto index = [&](Point p) {
      const auto [it, inserted] = ids.emplace(std::pair{p.x, p.y}, std::uint32_t(points.size()));
      if (inserted) points.push_back(p);
      return it->second;
    };
    for (const auto& piece : pieces) {
      if (piece.size() != 3) return false;
      Triangle t;
      t.v = {index(piece[0]), index(piece[1]), index(piece[2])};
      const double area = orientation(points[t.v[0]], points[t.v[1]], points[t.v[2]]);
      if (area == 0) continue;
      if (area < 0) std::swap(t.v[1], t.v[2]);
      triangles.push_back(t);
    }
    std::unordered_map<std::uint64_t, std::pair<std::uint32_t, int>> edges;
    edges.reserve(triangles.size() * 3);
    for (std::uint32_t t = 0; t < triangles.size(); ++t)
      for (int e = 0; e < 3; ++e) {
        const auto a = triangles[t].v[std::size_t(e)], b = triangles[t].v[std::size_t((e + 1) % 3)];
        const auto reverse = edges.find((std::uint64_t(b) << 32) | a);
        if (reverse != edges.end()) {
          triangles[t].n[std::size_t(e)] = std::int32_t(reverse->second.first);
          triangles[reverse->second.first].n[std::size_t(reverse->second.second)] = std::int32_t(t);
        } else {
          edges.emplace((std::uint64_t(a) << 32) | b, std::pair{t, e});
        }
      }
    std::vector<std::array<std::uint32_t, 3>> stack;
    for (std::uint32_t t = 0; t < triangles.size(); ++t)
      for (int e = 0; e < 3; ++e)
        if (triangles[t].n[std::size_t(e)] > std::int32_t(t))
          stack.push_back({t, triangles[t].v[std::size_t(e)], triangles[t].v[std::size_t((e + 1) % 3)]});
    legalize(stack, kNoApex);
    return !triangles.empty();
  }

  // Inserts q; false when no triangle holds it.
  bool insert(Point q, std::uint32_t& hint) {
    const auto found = locate(q, hint);
    if (!found) return false;
    const auto t = *found;
    hint = t;
    const auto [a, b, c] = triangles[t].v;
    const auto [nab, nbc, nca] = triangles[t].n;
    const auto vq = std::uint32_t(points.size());
    points.push_back(q);
    const auto t1 = std::uint32_t(triangles.size()), t2 = t1 + 1;
    triangles.push_back({{b, c, vq}, {nbc, std::int32_t(t2), std::int32_t(t)}});
    triangles.push_back({{c, a, vq}, {nca, std::int32_t(t), std::int32_t(t1)}});
    triangles[t] = {{a, b, vq}, {nab, std::int32_t(t1), std::int32_t(t2)}};
    repoint(nbc, t, t1);
    repoint(nca, t, t2);
    std::vector<std::array<std::uint32_t, 3>> stack{{t, a, b}, {t1, b, c}, {t2, c, a}};
    legalize(stack, vq);
    return true;
  }

private:
  static constexpr std::uint32_t kNoApex = std::numeric_limits<std::uint32_t>::max();

  void repoint(std::int32_t triangle, std::uint32_t from, std::uint32_t to) {
    if (triangle < 0) return;
    for (auto& n : triangles[std::size_t(triangle)].n)
      if (n == std::int32_t(from)) n = std::int32_t(to);
  }
  [[nodiscard]] int edge_of(std::uint32_t t, std::uint32_t a, std::uint32_t b) const noexcept {
    for (int e = 0; e < 3; ++e)
      if (triangles[t].v[std::size_t(e)] == a && triangles[t].v[std::size_t((e + 1) % 3)] == b) return e;
    return -1;
  }
  [[nodiscard]] bool strictly_inside(std::uint32_t t, Point q) const noexcept {
    const auto& v = triangles[t].v;
    return orientation(points[v[0]], points[v[1]], q) > 0 && orientation(points[v[1]], points[v[2]], q) > 0 &&
           orientation(points[v[2]], points[v[0]], q) > 0;
  }
  [[nodiscard]] std::optional<std::uint32_t> locate(Point q, std::uint32_t hint) const {
    if (triangles.empty()) return std::nullopt;
    auto t = std::min<std::uint32_t>(hint, std::uint32_t(triangles.size() - 1));
    for (std::size_t steps = 0; steps < triangles.size(); ++steps) {
      const auto& tri = triangles[t];
      int move = -1;
      for (int e = 0; e < 3 && move < 0; ++e) {
        // Rotate the starting edge so the walk cannot cycle.
        const int k = (e + int(steps % 3)) % 3;
        if (orientation(points[tri.v[std::size_t(k)]], points[tri.v[std::size_t((k + 1) % 3)]], q) < 0) move = k;
      }
      if (move < 0) return strictly_inside(t, q) ? std::optional{t} : std::nullopt;
      if (tri.n[std::size_t(move)] < 0) break;
      t = std::uint32_t(tri.n[std::size_t(move)]);
    }
    // Blocked by a concave outline: search every triangle.
    for (std::uint32_t k = 0; k < triangles.size(); ++k)
      if (strictly_inside(k, q)) return k;
    return std::nullopt;
  }
  // Flips each stacked edge (triangle, a, b) whose opposite vertex lies in its circle.
  void legalize(std::vector<std::array<std::uint32_t, 3>>& stack, std::uint32_t apex) {
    std::size_t budget = 64 * triangles.size() + 64;
    while (!stack.empty() && budget-- > 0) {
      const auto [u, a, b] = stack.back();
      stack.pop_back();
      const int e = edge_of(u, a, b);
      if (e < 0) continue;
      const auto w = triangles[u].n[std::size_t(e)];
      if (w < 0) continue;
      const int f = edge_of(std::uint32_t(w), b, a);
      if (f < 0) continue;
      const auto c = triangles[u].v[std::size_t((e + 2) % 3)];
      const auto d = triangles[std::size_t(w)].v[std::size_t((f + 2) % 3)];
      if (!(incircle(points[a], points[b], points[c], points[d]) > 0)) continue;
      // The quadrilateral a d b c must stay convex for the flip.
      if (!(orientation(points[c], points[a], points[d]) > 0) || !(orientation(points[d], points[b], points[c]) > 0))
        continue;
      const auto n_bc = triangles[u].n[std::size_t((e + 1) % 3)], n_ca = triangles[u].n[std::size_t((e + 2) % 3)];
      const auto n_ad = triangles[std::size_t(w)].n[std::size_t((f + 1) % 3)];
      const auto n_db = triangles[std::size_t(w)].n[std::size_t((f + 2) % 3)];
      triangles[u] = {{c, a, d}, {n_ca, n_ad, w}};
      triangles[std::size_t(w)] = {{d, b, c}, {n_db, n_bc, std::int32_t(u)}};
      repoint(n_ad, std::uint32_t(w), u);
      repoint(n_bc, u, std::uint32_t(w));
      if (apex == kNoApex) {
        stack.push_back({u, c, a}), stack.push_back({u, a, d});
        stack.push_back({std::uint32_t(w), d, b}), stack.push_back({std::uint32_t(w), b, c});
      } else if (c == apex) {
        stack.push_back({u, a, d}), stack.push_back({std::uint32_t(w), d, b});
      } else if (d == apex) {
        stack.push_back({u, c, a}), stack.push_back({std::uint32_t(w), b, c});
      }
    }
  }
};
}  // namespace

std::optional<PuppetCoverage> puppet_coverage(const CoverageSource& source, double expansion) {
  const auto bounds = coverage_source_bounds(source);
  if (!bounds) return std::nullopt;
  const double extent = std::max(bounds->width, bounds->height);
  if (!(extent > 0) || !std::isfinite(extent)) return std::nullopt;
  PuppetCoverage result;
  auto& lattice = result.lattice;
  lattice.cell = extent / kCoverageCells;
  const double margin = expansion + 3 * lattice.cell + 0.02 * extent;
  lattice.i0 = std::int64_t(std::floor((bounds->x - margin) / lattice.cell));
  lattice.j0 = std::int64_t(std::floor((bounds->y - margin) / lattice.cell));
  lattice.columns = std::int32_t(std::int64_t(std::ceil((bounds->x + bounds->width + margin) / lattice.cell)) - lattice.i0 + 1);
  lattice.rows = std::int32_t(std::int64_t(std::ceil((bounds->y + bounds->height + margin) / lattice.cell)) - lattice.j0 + 1);
  result.covered.assign(lattice.size(), 0);
  cover_source(lattice, result.covered, source);
  fingerprint_puppet_coverage(result);
  return result;
}

void fingerprint_puppet_coverage(PuppetCoverage& coverage) noexcept {
  const auto& lattice = coverage.lattice;
  std::uint64_t fingerprint = mix(mix(mix(0, lattice.cell), std::uint64_t(lattice.i0)), std::uint64_t(lattice.j0));
  fingerprint = mix(mix(fingerprint, std::uint64_t(lattice.columns)), std::uint64_t(lattice.rows));
  for (std::size_t i = 0; i < coverage.covered.size(); i += 8) {
    std::uint64_t word = 0;
    for (std::size_t k = 0; k < 8 && i + k < coverage.covered.size(); ++k) word |= std::uint64_t(coverage.covered[i + k]) << k;
    fingerprint = mix(fingerprint, word);
  }
  coverage.fingerprint = fingerprint;
}

std::shared_ptr<const PuppetMesh> build_puppet_mesh(const PuppetCoverage& coverage, const PuppetMeshOptions& options,
                                                    std::string& problem, std::stop_token stop) {
  const auto& lattice = coverage.lattice;
  if (std::ranges::none_of(coverage.covered, [](std::uint8_t c) { return c != 0; })) {
    problem = "The Puppet has no visible artwork to mesh";
    return {};
  }
  RegionField field{&lattice, {}};
  {
    const auto outside = distance_field(lattice, coverage.covered, true);
    const auto inside = distance_field(lattice, coverage.covered, false);
    field.values.resize(outside.size());
    for (std::size_t i = 0; i < outside.size(); ++i)
      field.values[i] = coverage.covered[i] ? options.expansion + inside[i] * lattice.cell
                                            : options.expansion - outside[i] * lattice.cell;
  }
  double area = 0;
  double left = kInfinity, top = kInfinity, right = -kInfinity, bottom = -kInfinity;
  for (std::int32_t j = 0; j < lattice.rows; ++j)
    for (std::int32_t i = 0; i < lattice.columns; ++i)
      if (field.values[lattice.index(i, j)] > 0) {
        area += lattice.cell * lattice.cell;
        const Point p = lattice.at(i, j);
        left = std::min(left, p.x), top = std::min(top, p.y), right = std::max(right, p.x), bottom = std::max(bottom, p.y);
      }
  if (!(area > 0)) {
    problem = "The Puppet has no visible artwork to mesh";
    return {};
  }
  const Rect region{left - lattice.cell, top - lattice.cell, right - left + 2 * lattice.cell, bottom - top + 2 * lattice.cell};
  const double triangles = std::clamp(double(options.triangles), double(kMinimumPuppetTriangles), double(kMaximumPuppetTriangles));
  const double spacing = std::max(std::sqrt(4 * area / (std::numbers::sqrt3 * triangles)), 2 * lattice.cell);
  const double step = spacing * 0.5;

  std::vector<std::vector<Point>> loops;
  for (const auto& loop : region_outline(field, region, step)) {
    auto cleaned = clean_loop(loop, 0.3 * step, 0.9 * spacing);
    if (cleaned.size() >= 3 && std::abs(signed_area(cleaned)) >= 0.3 * spacing * spacing) loops.push_back(std::move(cleaned));
  }
  if (loops.empty()) {
    problem = "The Puppet artwork is too small for its mesh";
    return {};
  }
  Triangulation triangulation;
  if (!triangulation.build(loops, stop)) {
    problem = stop.stop_requested() ? "Puppet meshing was cancelled" : "The Puppet outline could not be meshed";
    return {};
  }
  // Interior points on a triangular lattice, clear of the outline.
  const double row_step = spacing * std::numbers::sqrt3 * 0.5;
  std::uint32_t hint = 0;
  std::int64_t row = 0;
  for (double y = region.y + row_step * 0.5; y < region.y + region.height; y += row_step, ++row) {
    if (stop.stop_requested()) {
      problem = "Puppet meshing was cancelled";
      return {};
    }
    const double shift = (row % 2) ? spacing * 0.5 : 0.0;
    for (double x = region.x + shift + spacing * 0.25; x < region.x + region.width; x += spacing) {
      const Point p{x, y};
      if (field.at(p) < 0.55 * spacing) continue;
      if (!triangulation.insert(p, hint)) {
        // On an edge: a tiny deterministic nudge places it in a triangle.
        (void)triangulation.insert({p.x + spacing * 1.3e-6, p.y + spacing * 0.7e-6}, hint);
      }
    }
  }

  auto mesh = std::make_shared<PuppetMesh>();
  mesh->rest = std::move(triangulation.points);
  mesh->spacing = spacing;
  for (const auto& t : triangulation.triangles) {
    if (!(orientation(mesh->rest[t.v[0]], mesh->rest[t.v[1]], mesh->rest[t.v[2]]) > 1e-12 * spacing * spacing)) continue;
    mesh->triangles.push_back(t.v);
    for (int e = 0; e < 3; ++e)
      if (t.n[std::size_t(e)] < 0) mesh->boundary.push_back({t.v[std::size_t(e)], t.v[std::size_t((e + 1) % 3)]});
  }
  if (mesh->triangles.empty()) {
    problem = "The Puppet outline could not be meshed";
    return {};
  }
  // Islands by union-find over triangle corners.
  std::vector<std::uint32_t> parent(mesh->rest.size());
  std::iota(parent.begin(), parent.end(), 0u);
  const auto root = [&](std::uint32_t v) {
    while (parent[v] != v) v = parent[v] = parent[parent[v]];
    return v;
  };
  for (const auto& t : mesh->triangles)
    for (int e = 1; e < 3; ++e) parent[root(t[std::size_t(e)])] = root(t[0]);
  std::unordered_map<std::uint32_t, std::uint32_t> component_of;
  mesh->vertex_component.resize(mesh->rest.size());
  for (std::uint32_t v = 0; v < mesh->rest.size(); ++v) {
    const auto [it, inserted] = component_of.emplace(root(v), std::uint32_t(component_of.size()));
    mesh->vertex_component[v] = it->second;
  }
  mesh->components = std::uint32_t(component_of.size());
  std::uint64_t fingerprint = mix(mix(coverage.fingerprint, std::uint64_t(options.triangles)), options.expansion);
  mesh->fingerprint = fingerprint;
  mesh->index();
  return mesh;
}
}  // namespace vecto::core
