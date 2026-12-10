#include "vecto/core/raster_warp_mesh.hpp"

#include "vecto/core/work_pool.hpp"
#include "../geometry/point_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using geometry::point_math::finite_point;
using geometry::point_math::include_point;
using geometry::point_math::length;
using geometry::point_math::midpoint;
using geometry::point_math::orientation;
using geometry::point_math::sub;

// Lattice coordinates pack into one key; cells are far below 2^31 lattice units.
std::uint64_t key_of(std::int64_t x, std::int64_t y) noexcept {
  return (std::uint64_t(std::uint32_t(x)) << 32U) | std::uint32_t(y);
}
// A quadtree node at lattice origin (x, y) with side `size`.
struct Node final {
  std::int64_t x{}, y{}, size{};
};
std::uint64_t node_key(const Node& n) noexcept { return key_of(n.x, n.y) ^ (std::uint64_t(n.size) * 0x9E3779B97F4A7C15ULL); }

// One root cell's work. Lattice points are mapped once per root; a point shared
// with a neighbouring root is mapped there too, to the same value (the map is a
// pure function of the point), so shared edges stay identical.
struct Root final {
  const std::function<std::optional<Point>(Point)>* map{};
  Point origin{};
  double unit{};
  std::unordered_map<std::uint64_t, Point> mapped;
  std::vector<Node> leaves;
  std::vector<std::uint64_t> split;
  bool failed{};

  Point rest(std::int64_t x, std::int64_t y) const noexcept {
    return {origin.x + double(x) * unit, origin.y + double(y) * unit};
  }
  Point at(std::int64_t x, std::int64_t y) {
    const auto [it, inserted] = mapped.try_emplace(key_of(x, y));
    if (inserted) {
      const auto result = (*map)(rest(x, y));
      if (!result || !finite_point(*result)) { failed = true; it->second = rest(x, y); }
      else it->second = *result;
    }
    return it->second;
  }
  // Deviation of the map from the two-triangle interpolation of the node.
  double error(const Node& n) {
    const auto h = n.size / 2;
    const Point a = at(n.x, n.y), b = at(n.x + n.size, n.y), c = at(n.x + n.size, n.y + n.size),
                d = at(n.x, n.y + n.size);
    double worst = length(sub(at(n.x + h, n.y + h), midpoint(a, c)));
    worst = std::max(worst, length(sub(at(n.x + h, n.y), midpoint(a, b))));
    worst = std::max(worst, length(sub(at(n.x + n.size, n.y + h), midpoint(b, c))));
    worst = std::max(worst, length(sub(at(n.x + h, n.y + n.size), midpoint(c, d))));
    return std::max(worst, length(sub(at(n.x, n.y + h), midpoint(d, a))));
  }
  // Breadth first, so the vertex budget leaves the cell evenly coarse.
  void subdivide(Node root, double tolerance, std::size_t budget, const std::function<bool(Rect)>& loose) {
    std::vector<Node> level{root};
    std::size_t vertices = 4;
    while (!level.empty() && !failed) {
      std::vector<Node> next;
      for (const auto& n : level) {
        const double unit_size = double(n.size) * unit;
        const double limit = loose && loose(Rect{origin.x + double(n.x) * unit, origin.y + double(n.y) * unit, unit_size, unit_size})
            ? tolerance * 16 : tolerance;
        if (n.size < 2 || vertices + 5 > budget || error(n) <= limit) { leaves.push_back(n); continue; }
        split.push_back(node_key(n));
        vertices += 5;
        const auto h = n.size / 2;
        for (const auto& [dx, dy] : std::array<std::pair<std::int64_t, std::int64_t>, 4>{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}})
          next.push_back({n.x + dx * h, n.y + dy * h, h});
      }
      level = std::move(next);
    }
  }
};

// Triangulates a root's leaves into `patch`. A leaf whose neighbour is finer
// takes the neighbour's vertices on the shared edge and fans from its centre.
void triangulate(Root& root, const std::unordered_set<std::uint64_t>& split, RasterWarpPatch& patch, bool& folded) {
  std::vector<std::pair<std::int64_t, std::int64_t>> hanging, ring;
  // Vertices a finer neighbour adds strictly inside the edge from (x, y) along
  // (dx, dy) of length `size`; the neighbour lies on the side (nx, ny).
  const auto collect = [&](auto& self, std::int64_t x, std::int64_t y, std::int64_t dx, std::int64_t dy,
                           std::int64_t size, std::int64_t nx, std::int64_t ny) -> void {
    const std::int64_t ox = std::min(x, x + dx * size) + (nx < 0 ? -size : 0);
    const std::int64_t oy = std::min(y, y + dy * size) + (ny < 0 ? -size : 0);
    if (size < 2 || !split.contains(node_key({ox, oy, size}))) return;
    const auto h = size / 2;
    self(self, x, y, dx, dy, h, nx, ny);
    hanging.emplace_back(x + dx * h, y + dy * h);
    self(self, x + dx * h, y + dy * h, dx, dy, h, nx, ny);
  };
  std::unordered_map<std::uint64_t, std::uint16_t> local;
  const auto index = [&](std::int64_t x, std::int64_t y) -> std::uint16_t {
    const auto [it, inserted] = local.try_emplace(key_of(x, y), std::uint16_t(patch.positions.size()));
    if (inserted) {
      patch.positions.push_back(root.at(x, y));
      patch.rest_positions.push_back(root.rest(x, y));
    }
    return it->second;
  };
  std::vector<std::uint16_t> ids;
  for (const auto& n : root.leaves) {
    const auto s = n.size;
    // Counter-clockwise in lattice space: bottom, right, top, left edges.
    ring.clear();
    const auto edge = [&](std::int64_t x, std::int64_t y, std::int64_t dx, std::int64_t dy, std::int64_t nx,
                          std::int64_t ny) {
      ring.emplace_back(x, y);
      hanging.clear();
      collect(collect, x, y, dx, dy, s, nx, ny);
      ring.insert(ring.end(), hanging.begin(), hanging.end());
    };
    edge(n.x, n.y, 1, 0, 0, -1);
    edge(n.x + s, n.y, 0, 1, 1, 0);
    edge(n.x + s, n.y + s, -1, 0, 0, 1);
    edge(n.x, n.y + s, 0, -1, -1, 0);
    ids.clear();
    for (const auto& [x, y] : ring) ids.push_back(index(x, y));
    const auto emit = [&](std::uint16_t a, std::uint16_t b, std::uint16_t c) {
      patch.indices.insert(patch.indices.end(), {a, b, c});
      if (orientation(patch.rest_positions[a], patch.rest_positions[b], patch.rest_positions[c]) *
              orientation(patch.positions[a], patch.positions[b], patch.positions[c]) < 0)
        folded = true;
    };
    if (ids.size() == 4) {
      emit(ids[0], ids[1], ids[2]);
      emit(ids[0], ids[2], ids[3]);
    } else {
      const auto centre = index(n.x + s / 2, n.y + s / 2);
      for (std::size_t k = 0; k < ids.size(); ++k) emit(centre, ids[k], ids[(k + 1) % ids.size()]);
    }
  }
  bool first = true;
  for (const auto& p : patch.positions) include_point(patch.target_bounds, first, p);
}
}  // namespace

std::shared_ptr<RasterWarpMesh> make_raster_warp_mesh(
    std::span<const RasterWarpCell> cells, const std::function<std::optional<Point>(Point)>& map,
    const RasterWarpOptions& options) {
  if (cells.empty()) return {};
  const double side = std::max(cells.front().rest.width, cells.front().rest.height);
  if (!(side > 0) || !std::isfinite(side)) return {};
  // The lattice unit is the smallest allowed cell; a root spans 2^depth units.
  // Seven levels keep a patch within 16-bit indices.
  int depth = 0;
  while (depth < 7 && side / double(std::int64_t{1} << (depth + 1)) >= options.minimum_cell) ++depth;
  const std::int64_t root_size = std::int64_t{1} << depth;
  Point origin{cells.front().rest.x, cells.front().rest.y};
  for (const auto& cell : cells) origin = {std::min(origin.x, cell.rest.x), std::min(origin.y, cell.rest.y)};
  const std::size_t budget = std::max<std::size_t>(4, options.maximum_vertices / cells.size());
  std::vector<Root> roots(cells.size());
  // Roots subdivide, then triangulate, independently; only the split nodes
  // (for stitching across root edges) are merged between the two passes.
  const auto run = [&](const std::function<void(std::size_t)>& task) {
    if (options.parallel) parallel_work(cells.size(), cells.size() * 65536, task);
    else for (std::size_t i = 0; i < cells.size(); ++i) task(i);
  };
  run([&](std::size_t i) {
    auto& root = roots[i];
    root.map = &map;
    root.origin = origin;
    root.unit = side / double(root_size);
    root.subdivide({std::llround((cells[i].rest.x - origin.x) / side) * root_size,
                    std::llround((cells[i].rest.y - origin.y) / side) * root_size, root_size},
                   options.tolerance, budget, options.loose);
  });
  std::unordered_set<std::uint64_t> split;
  for (const auto& root : roots) {
    if (root.failed) return {};
    split.insert(root.split.begin(), root.split.end());
  }
  auto mesh = std::make_shared<RasterWarpMesh>();
  mesh->patches.resize(cells.size());
  std::vector<char> folded(cells.size(), 0);
  run([&](std::size_t i) {
    auto& patch = mesh->patches[i];
    patch.tile_x = cells[i].tile_x;
    patch.tile_y = cells[i].tile_y;
    patch.rest = cells[i].rest;
    bool patch_folded = false;
    triangulate(roots[i], split, patch, patch_folded);
    folded[i] = patch_folded;
  });
  bool empty = true;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    if (roots[i].failed) return {};
    mesh->folded = mesh->folded || folded[i];
    for (const auto& p : mesh->patches[i].positions) include_point(mesh->target_bounds, empty, p);
  }
  mesh->rest_domain = cells.front().rest;
  for (const auto& cell : cells) {
    const double right = std::max(mesh->rest_domain.x + mesh->rest_domain.width, cell.rest.x + cell.rest.width);
    const double bottom = std::max(mesh->rest_domain.y + mesh->rest_domain.height, cell.rest.y + cell.rest.height);
    mesh->rest_domain.x = std::min(mesh->rest_domain.x, cell.rest.x);
    mesh->rest_domain.y = std::min(mesh->rest_domain.y, cell.rest.y);
    mesh->rest_domain.width = right - mesh->rest_domain.x;
    mesh->rest_domain.height = bottom - mesh->rest_domain.y;
  }
  return mesh;
}

std::shared_ptr<const RasterWarpMesh> transport_raster_warp_mesh(
    const RasterWarpMesh& input, const std::function<std::optional<Point>(Point)>& map) {
  auto mesh = std::make_shared<RasterWarpMesh>(input);
  mesh->target_bounds = {};
  mesh->folded = input.folded;
  bool empty = true;
  for (auto& patch : mesh->patches) {
    bool first = true;
    patch.target_bounds = {};
    for (auto& p : patch.positions) {
      const auto result = map(p);
      if (!result || !finite_point(*result)) return {};
      p = *result;
      include_point(patch.target_bounds, first, p);
      include_point(mesh->target_bounds, empty, p);
    }
    for (std::size_t i = 0; i + 2 < patch.indices.size(); i += 3) {
      const auto a = patch.indices[i], b = patch.indices[i + 1], c = patch.indices[i + 2];
      if (orientation(patch.rest_positions[a], patch.rest_positions[b], patch.rest_positions[c]) *
              orientation(patch.positions[a], patch.positions[b], patch.positions[c]) < 0)
        mesh->folded = true;
    }
  }
  return mesh;
}
}  // namespace vecto::core
