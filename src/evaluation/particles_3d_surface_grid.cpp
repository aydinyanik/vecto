#include "particles_3d_surface_grid.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <list>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
namespace {

using Vec = std::array<double, 3>;

Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double squared(const Vec& a) { return dot(a, a); }

double point_segment_squared(const Vec& point, const Vec& a, const Vec& b) {
  const Vec along = sub(b, a);
  const double size = squared(along);
  double s = size > 0 ? dot(sub(point, a), along) / size : 0;
  s = std::clamp(s, 0., 1.);
  return squared(sub(point, Vec{a[0] + along[0] * s, a[1] + along[1] * s, a[2] + along[2] * s}));
}

// Squared distance from `point` to the triangle a-b-c, which has an area.
double point_triangle_squared(const Vec& point, const Vec& a, const Vec& b, const Vec& c) {
  const Vec ac = sub(a, c), bc = sub(b, c), pc = sub(point, c);
  const double m13 = squared(ac), m23 = squared(bc), d = dot(ac, bc);
  const double inverse = 1 / std::max(m13 * m23 - d * d, 1e-300);
  const double u = dot(ac, pc), v = dot(bc, pc);
  // Barycentric coordinates of the closest point of the triangle's plane.
  const double wa = inverse * (m23 * u - d * v);
  const double wb = inverse * (m13 * v - d * u);
  const double wc = 1 - wa - wb;
  if (wa >= 0 && wb >= 0 && wc >= 0) {
    const Vec closest{wa * a[0] + wb * b[0] + wc * c[0], wa * a[1] + wb * b[1] + wc * c[1],
        wa * a[2] + wb * b[2] + wc * c[2]};
    return squared(sub(point, closest));
  }
  // Outside: the closest point lies on one of the two edges the signs leave.
  if (wa > 0) return std::min(point_segment_squared(point, a, b), point_segment_squared(point, a, c));
  if (wb > 0) return std::min(point_segment_squared(point, a, b), point_segment_squared(point, b, c));
  return std::min(point_segment_squared(point, a, c), point_segment_squared(point, b, c));
}

// Twice the signed area of (0,0)-(x1,y1)-(x2,y2) and its sign, with ties broken by the
// coordinates so that two triangles sharing an edge never both claim a point on it, or both
// reject it. Zero only for coincident points.
int orientation(double x1, double y1, double x2, double y2, double& area) {
  area = y1 * x2 - x1 * y2;
  if (area > 0) return 1;
  if (area < 0) return -1;
  if (y2 > y1) return 1;
  if (y2 < y1) return -1;
  if (x1 > x2) return 1;
  if (x1 < x2) return -1;
  return 0;
}

// Whether (x0,y0) lies in the triangle (x1,y1)-(x2,y2)-(x3,y3), with its barycentric
// coordinates in a, b and c.
bool point_in_triangle(double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3,
    double& a, double& b, double& c) {
  x1 -= x0; x2 -= x0; x3 -= x0;
  y1 -= y0; y2 -= y0; y3 -= y0;
  const int sign_a = orientation(x2, y2, x3, y3, a);
  if (sign_a == 0) return false;
  if (orientation(x3, y3, x1, y1, b) != sign_a) return false;
  if (orientation(x1, y1, x2, y2, c) != sign_a) return false;
  const double sum = a + b + c;
  if (sum == 0) return false;
  a /= sum;
  b /= sum;
  c /= sum;
  return true;
}

// Whether every piece of the mesh is a closed surface: after joining vertices at equal
// positions, each edge of a piece belongs to an even number of its triangles.
bool closed_surface(const Particle3DSurfaceMesh& mesh) {
  struct Key final {
    std::array<std::uint64_t, 3> bits;
    bool operator==(const Key&) const = default;
  };
  struct KeyHash final {
    std::size_t operator()(const Key& key) const noexcept {
      std::uint64_t hash = 1469598103934665603ULL;
      for (const auto word : key.bits) hash = (hash ^ word) * 1099511628211ULL;
      return std::size_t(hash);
    }
  };
  std::unordered_map<Key, std::uint32_t, KeyHash> joined;
  joined.reserve(mesh.positions.size());
  std::vector<std::uint32_t> vertex(mesh.positions.size());
  for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
    // Positive and negative zero are one position.
    Key key;
    for (std::size_t axis = 0; axis < 3; ++axis) key.bits[axis] = std::bit_cast<std::uint64_t>(mesh.positions[v][axis] + 0.);
    vertex[v] = joined.try_emplace(key, std::uint32_t(joined.size())).first->second;
  }
  // One entry per triangle edge: piece, lower vertex, higher vertex.
  std::vector<std::array<std::uint32_t, 3>> edges;
  edges.reserve(mesh.triangles.size() * 3);
  for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
    const auto& triangle = mesh.triangles[t];
    for (std::size_t corner = 0; corner < 3; ++corner) {
      const auto first = vertex[triangle[corner]], second = vertex[triangle[(corner + 1) % 3]];
      if (first == second) continue;
      edges.push_back({mesh.pieces[t], std::min(first, second), std::max(first, second)});
    }
  }
  if (edges.empty()) return false;
  std::ranges::sort(edges);
  for (std::size_t begin = 0; begin < edges.size();) {
    std::size_t end = begin + 1;
    while (end < edges.size() && edges[end] == edges[begin]) ++end;
    if ((end - begin) % 2 != 0) return false;
    begin = end;
  }
  return true;
}

// The grid being baked: squared distances, in cells, and the triangle each came from.
struct Bake final {
  std::array<std::uint32_t, 3> size{};
  std::vector<double> squared;
  std::vector<std::uint32_t> closest;
  std::vector<std::array<Vec, 3>> triangles; // In grid coordinates (cells from the first point).

  [[nodiscard]] std::size_t at(std::uint32_t i, std::uint32_t j, std::uint32_t k) const noexcept {
    return i + std::size_t(size[0]) * (j + std::size_t(size[1]) * k);
  }
  void offer(std::size_t point, const Vec& position, std::uint32_t triangle) {
    const auto& corners = triangles[triangle];
    const double distance = point_triangle_squared(position, corners[0], corners[1], corners[2]);
    if (distance < squared[point]) {
      squared[point] = distance;
      closest[point] = triangle;
    }
  }
};

constexpr std::uint32_t kNoTriangle = std::numeric_limits<std::uint32_t>::max();

// Exact distances at the points within one cell of each triangle's bounds.
void near_band(Bake& bake) {
  for (std::uint32_t t = 0; t < bake.triangles.size(); ++t) {
    const auto& corners = bake.triangles[t];
    std::array<std::uint32_t, 3> low{}, high{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      const double least = std::min({corners[0][axis], corners[1][axis], corners[2][axis]});
      const double most = std::max({corners[0][axis], corners[1][axis], corners[2][axis]});
      const double limit = double(bake.size[axis] - 1);
      low[axis] = std::uint32_t(std::clamp(std::floor(least) - 1, 0., limit));
      high[axis] = std::uint32_t(std::clamp(std::ceil(most) + 1, 0., limit));
    }
    for (auto k = low[2]; k <= high[2]; ++k)
      for (auto j = low[1]; j <= high[1]; ++j)
        for (auto i = low[0]; i <= high[0]; ++i)
          bake.offer(bake.at(i, j, k), Vec{double(i), double(j), double(k)}, t);
  }
}

// Carries the nearest triangles outwards: each point tries the triangles of its neighbours
// behind it in the sweep direction.
void sweep(Bake& bake, int di, int dj, int dk) {
  const auto range = [](int step, std::uint32_t size, int& first, int& last) {
    if (step > 0) {
      first = 1;
      last = int(size);
    } else {
      first = int(size) - 2;
      last = -1;
    }
  };
  int i0 = 0, i1 = 0, j0 = 0, j1 = 0, k0 = 0, k1 = 0;
  range(di, bake.size[0], i0, i1);
  range(dj, bake.size[1], j0, j1);
  range(dk, bake.size[2], k0, k1);
  for (int k = k0; k != k1; k += dk)
    for (int j = j0; j != j1; j += dj)
      for (int i = i0; i != i1; i += di) {
        const auto point = bake.at(std::uint32_t(i), std::uint32_t(j), std::uint32_t(k));
        const Vec position{double(i), double(j), double(k)};
        for (int corner = 1; corner < 8; ++corner) {
          const auto from = bake.at(std::uint32_t(i - ((corner & 1) ? di : 0)), std::uint32_t(j - ((corner & 2) ? dj : 0)),
              std::uint32_t(k - ((corner & 4) ? dk : 0)));
          const auto triangle = bake.closest[from];
          if (triangle != kNoTriangle && triangle != bake.closest[point]) bake.offer(point, position, triangle);
        }
      }
}

// Marks the points inside each piece: along every row in x, a point is inside when an odd
// number of the piece's triangles lie before it.
std::vector<std::uint8_t> inside_points(const Bake& bake, const Particle3DSurfaceMesh& mesh,
    const std::vector<std::uint32_t>& kept) {
  const auto total = std::size_t(bake.size[0]) * bake.size[1] * bake.size[2];
  std::vector<std::uint8_t> inside(total, 0), crossings(total, 0);
  // Triangles in piece order, so each piece is counted and cleared on its own.
  std::vector<std::uint32_t> order(bake.triangles.size());
  for (std::uint32_t t = 0; t < order.size(); ++t) order[t] = t;
  std::ranges::stable_sort(order, {}, [&](std::uint32_t t) { return mesh.pieces[kept[t]]; });
  for (std::size_t begin = 0; begin < order.size();) {
    std::size_t end = begin;
    const auto piece = mesh.pieces[kept[order[begin]]];
    std::uint32_t j_low = bake.size[1], j_high = 0, k_low = bake.size[2], k_high = 0;
    for (; end < order.size() && mesh.pieces[kept[order[end]]] == piece; ++end) {
      const auto& c = bake.triangles[order[end]];
      const double j_least = std::ceil(std::min({c[0][1], c[1][1], c[2][1]}));
      const double j_most = std::floor(std::max({c[0][1], c[1][1], c[2][1]}));
      const double k_least = std::ceil(std::min({c[0][2], c[1][2], c[2][2]}));
      const double k_most = std::floor(std::max({c[0][2], c[1][2], c[2][2]}));
      if (j_most < 0 || k_most < 0 || j_least > double(bake.size[1] - 1) || k_least > double(bake.size[2] - 1)) continue;
      const auto j0 = std::uint32_t(std::max(j_least, 0.)), j1 = std::uint32_t(std::min(j_most, double(bake.size[1] - 1)));
      const auto k0 = std::uint32_t(std::max(k_least, 0.)), k1 = std::uint32_t(std::min(k_most, double(bake.size[2] - 1)));
      for (auto k = k0; k <= k1; ++k)
        for (auto j = j0; j <= j1; ++j) {
          double a, b, weight;
          if (!point_in_triangle(double(j), double(k), c[0][1], c[0][2], c[1][1], c[1][2], c[2][1], c[2][2], a, b, weight))
            continue;
          // The first point at or after the crossing.
          const double crossing = std::ceil(a * c[0][0] + b * c[1][0] + weight * c[2][0]);
          if (crossing >= double(bake.size[0])) continue;
          ++crossings[bake.at(crossing < 0 ? 0 : std::uint32_t(crossing), j, k)];
          j_low = std::min(j_low, j);
          j_high = std::max(j_high, j);
          k_low = std::min(k_low, k);
          k_high = std::max(k_high, k);
        }
    }
    for (auto k = k_low; k <= k_high && k < bake.size[2]; ++k)
      for (auto j = j_low; j <= j_high && j < bake.size[1]; ++j) {
        std::uint8_t passed = 0;
        for (std::uint32_t i = 0; i < bake.size[0]; ++i) {
          const auto point = bake.at(i, j, k);
          passed = std::uint8_t(passed + crossings[point]);
          crossings[point] = 0;
          if (passed & 1) inside[point] = 1;
        }
      }
    begin = end;
  }
  return inside;
}

std::uint32_t float_word(double value) { return std::bit_cast<std::uint32_t>(float(value)); }
float word_float(std::uint32_t word) { return std::bit_cast<float>(word); }

// Retained grids, newest first, bounded by count and bytes.
struct Store final {
  std::mutex mutex;
  std::list<std::shared_ptr<const Particle3DSurfaceGrid>> grids;
};
Store& store() {
  static Store value;
  return value;
}
constexpr std::size_t kRetainedGrids = 16;
constexpr std::size_t kRetainedBytes = std::size_t(256) << 20;

} // namespace

std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_bake_surface_grid(const Particle3DSurfaceMesh& mesh,
    std::uint32_t resolution, std::uint64_t digest) {
  if (mesh.pieces.size() != mesh.triangles.size()) throw std::runtime_error("3D particle surface mesh is malformed.");
  // Triangles with an area, and the bounds of their corners.
  std::vector<std::uint32_t> kept;
  Vec low{}, high{};
  for (std::uint32_t t = 0; t < mesh.triangles.size(); ++t) {
    const auto& triangle = mesh.triangles[t];
    for (const auto index : triangle)
      if (index >= mesh.positions.size()) throw std::runtime_error("3D particle surface mesh is malformed.");
    const Vec &a = mesh.positions[triangle[0]], &b = mesh.positions[triangle[1]], &c = mesh.positions[triangle[2]];
    const Vec ab = sub(b, a), ac = sub(c, a);
    const Vec normal{ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0]};
    if (!(squared(normal) > 0) || !std::isfinite(squared(normal))) continue;
    if (kept.empty()) {
      low = a;
      high = a;
    }
    for (const auto index : triangle)
      for (std::size_t axis = 0; axis < 3; ++axis) {
        const double value = mesh.positions[index][axis];
        low[axis] = std::min(low[axis], value);
        high[axis] = std::max(high[axis], value);
      }
    kept.push_back(t);
  }
  if (kept.empty()) return nullptr;
  const double longest = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
  if (!(longest > 0)) return nullptr;

  // Cells: `resolution` along the longest side, larger while the grid holds too many points.
  Bake bake;
  double cell = longest / double(std::clamp<std::uint32_t>(resolution, 1, 4096));
  const auto measure = [&] {
    std::size_t points = 1;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      bake.size[axis] = std::uint32_t(std::ceil((high[axis] - low[axis]) / cell)) + 1 + 2 * kParticleSurfacePadding;
      points *= bake.size[axis];
    }
    return points;
  };
  std::size_t points = measure();
  while (points > kParticleSurfacePointLimit) {
    cell *= std::max(std::cbrt(double(points) / double(kParticleSurfacePointLimit)), 1.01);
    points = measure();
  }
  // The surface sits in the middle of the grid.
  Vec first{};
  for (std::size_t axis = 0; axis < 3; ++axis)
    first[axis] = .5 * (low[axis] + high[axis]) - .5 * cell * double(bake.size[axis] - 1);

  bake.squared.assign(points, std::numeric_limits<double>::infinity());
  bake.closest.assign(points, kNoTriangle);
  bake.triangles.reserve(kept.size());
  for (const auto t : kept) {
    auto& corners = bake.triangles.emplace_back();
    for (std::size_t corner = 0; corner < 3; ++corner)
      for (std::size_t axis = 0; axis < 3; ++axis)
        corners[corner][axis] = (mesh.positions[mesh.triangles[t][corner]][axis] - first[axis]) / cell;
  }
  near_band(bake);
  for (const int dk : {1, -1})
    for (const int dj : {1, -1})
      for (const int di : {1, -1}) sweep(bake, di, dj, dk);

  const bool closed = closed_surface(mesh);
  std::vector<std::uint8_t> inside;
  if (closed) inside = inside_points(bake, mesh, kept);

  auto grid = std::make_shared<Particle3DSurfaceGrid>();
  grid->digest = digest;
  auto& words = grid->words;
  words.reserve(kParticleSurfaceHeaderWords + points);
  words.insert(words.end(), {bake.size[0], bake.size[1], bake.size[2], float_word(cell)});
  for (const double value : first) words.push_back(float_word(value));
  words.push_back(closed ? 1U : 0U);
  for (const double value : low) words.push_back(float_word(value));
  for (const double value : high) words.push_back(float_word(value));
  words.resize(kParticleSurfaceHeaderWords, 0);
  for (std::size_t point = 0; point < points; ++point) {
    const double distance = std::sqrt(bake.squared[point]) * cell;
    words.push_back(float_word(closed && inside[point] ? -distance : distance));
  }
  return grid;
}

bool particle_3d_surface_closed(const Particle3DSurfaceMesh& mesh) { return closed_surface(mesh); }

std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_surface_grid(std::uint64_t digest, std::uint32_t resolution,
    const std::function<Particle3DSurfaceMesh()>& mesh) {
  return particle_3d_retained_surface_grid(digest, [&] { return particle_3d_bake_surface_grid(mesh(), resolution, digest); });
}

std::shared_ptr<const Particle3DSurfaceGrid> particle_3d_retained_surface_grid(std::uint64_t digest,
    const std::function<std::shared_ptr<const Particle3DSurfaceGrid>()>& make) {
  {
    auto& retained = store();
    std::lock_guard lock(retained.mutex);
    for (auto it = retained.grids.begin(); it != retained.grids.end(); ++it)
      if ((*it)->digest == digest) {
        retained.grids.splice(retained.grids.begin(), retained.grids, it);
        return retained.grids.front();
      }
  }
  auto grid = make();
  if (!grid) return nullptr;
  auto& retained = store();
  std::lock_guard lock(retained.mutex);
  retained.grids.push_front(grid);
  // The newest grid always stays; older ones go once the count or the bytes pass their bound.
  std::size_t bytes = 0, count = 0;
  for (auto it = retained.grids.begin(); it != retained.grids.end(); ++it) {
    bytes += (*it)->words.size() * sizeof(std::uint32_t);
    ++count;
    if (count > 1 && (count > kRetainedGrids || bytes > kRetainedBytes)) {
      retained.grids.erase(it, retained.grids.end());
      break;
    }
  }
  return grid;
}

float particle_3d_surface_distance(const Particle3DSurfaceGrid& grid, std::array<float, 3> point) {
  const auto& words = grid.words;
  if (words.size() < kParticleSurfaceHeaderWords) return std::numeric_limits<float>::infinity();
  const std::array<std::uint32_t, 3> size{words[0], words[1], words[2]};
  const float cell = word_float(words[3]);
  std::array<std::uint32_t, 3> base{};
  std::array<float, 3> share{};
  float outside = 0;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const float low = word_float(words[4 + axis]);
    const float high = low + cell * float(size[axis] - 1);
    const float held = std::clamp(point[axis], low, high);
    outside += (point[axis] - held) * (point[axis] - held);
    const float cells = (held - low) / cell;
    base[axis] = std::min(std::uint32_t(cells), size[axis] - 2);
    share[axis] = cells - float(base[axis]);
  }
  const auto read = [&](std::uint32_t i, std::uint32_t j, std::uint32_t k) {
    return word_float(words[kParticleSurfaceHeaderWords + i + std::size_t(size[0]) * (j + std::size_t(size[1]) * k)]);
  };
  const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
  const auto row = [&](std::uint32_t j, std::uint32_t k) {
    return mix(read(base[0], j, k), read(base[0] + 1, j, k), share[0]);
  };
  const float near = mix(row(base[1], base[2]), row(base[1] + 1, base[2]), share[1]);
  const float far = mix(row(base[1], base[2] + 1), row(base[1] + 1, base[2] + 1), share[1]);
  return mix(near, far, share[2]) + std::sqrt(outside);
}

} // namespace vecto::core
