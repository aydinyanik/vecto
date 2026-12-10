#include "rig_auto_weights.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace vecto::core {
namespace {
// Cells along the longest side of a part; finer detail comes from painting.
constexpr double kTargetCells = 128;
constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr std::size_t kKeptBones = 4;
constexpr double kSmallestWeight = 0.02;

// Shortest distance through covered nodes from the nodes on `bone`.
std::vector<double> geodesic(const CoverageLattice& lattice, const std::vector<std::uint8_t>& covered, const RigWeightBone& bone) {
  std::vector<double> distance(lattice.size(), kInfinity);
  using Entry = std::pair<double, std::size_t>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
  const double reach = lattice.cell * 0.75;
  for (std::int32_t j = 0; j < lattice.rows; ++j)
    for (std::int32_t i = 0; i < lattice.columns; ++i) {
      const auto at = lattice.index(i, j);
      if (!covered[at]) continue;
      if (const double d = coverage_segment_distance(lattice.at(i, j), bone.origin, bone.tip); d <= reach) {
        distance[at] = d;
        queue.push({d, at});
      }
    }
  static constexpr std::array<std::array<int, 2>, 8> kSteps{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}};
  while (!queue.empty()) {
    const auto [d, at] = queue.top();
    queue.pop();
    if (d > distance[at]) continue;
    const auto i = std::int32_t(at % std::size_t(lattice.columns)), j = std::int32_t(at / std::size_t(lattice.columns));
    for (const auto& [di, dj] : kSteps) {
      const auto ni = i + di, nj = j + dj;
      if (ni < 0 || nj < 0 || ni >= lattice.columns || nj >= lattice.rows) continue;
      const auto next = lattice.index(ni, nj);
      if (!covered[next]) continue;
      const double step = (di && dj ? std::numbers::sqrt2 : 1.0) * lattice.cell;
      if (d + step < distance[next]) {
        distance[next] = d + step;
        queue.push({d + step, next});
      }
    }
  }
  return distance;
}

// Jacobi-preconditioned conjugate gradients on (L + H) w = rhs over covered nodes,
// where L is the lattice Laplacian with free (Neumann) edges.
void solve_heat(const CoverageLattice& lattice, const std::vector<std::int32_t>& order, const std::vector<std::size_t>& nodes,
                const std::vector<double>& heat, const std::vector<double>& rhs, std::vector<double>& w) {
  const auto n = nodes.size();
  const double h2 = 1 / (lattice.cell * lattice.cell);
  std::vector<std::array<std::int32_t, 4>> neighbours(n);
  std::vector<double> diagonal(n);
  for (std::size_t k = 0; k < n; ++k) {
    const auto at = nodes[k];
    const auto i = std::int32_t(at % std::size_t(lattice.columns)), j = std::int32_t(at / std::size_t(lattice.columns));
    int count = 0;
    std::size_t slot = 0;
    for (const auto& [di, dj] : std::array<std::array<int, 2>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
      const auto ni = i + di, nj = j + dj;
      std::int32_t neighbour = -1;
      if (ni >= 0 && nj >= 0 && ni < lattice.columns && nj < lattice.rows) neighbour = order[lattice.index(ni, nj)];
      neighbours[k][slot++] = neighbour;
      if (neighbour >= 0) ++count;
    }
    diagonal[k] = count * h2 + heat[k];
  }
  const auto apply = [&](const std::vector<double>& x, std::vector<double>& out) {
    for (std::size_t k = 0; k < n; ++k) {
      double value = diagonal[k] * x[k];
      for (const auto neighbour : neighbours[k])
        if (neighbour >= 0) value -= h2 * x[std::size_t(neighbour)];
      out[k] = value;
    }
  };
  std::vector<double> r(n), z(n), p(n), q(n);
  apply(w, q);
  double norm_b = 0;
  for (std::size_t k = 0; k < n; ++k) {
    r[k] = rhs[k] - q[k];
    z[k] = r[k] / diagonal[k];
    p[k] = z[k];
    norm_b += rhs[k] * rhs[k];
  }
  if (!(norm_b > 0)) { std::ranges::fill(w, 0.0); return; }
  double rz = 0;
  for (std::size_t k = 0; k < n; ++k) rz += r[k] * z[k];
  const int limit = 4 * std::max(lattice.columns, lattice.rows) + 64;
  for (int iteration = 0; iteration < limit; ++iteration) {
    apply(p, q);
    double pq = 0;
    for (std::size_t k = 0; k < n; ++k) pq += p[k] * q[k];
    if (!(pq > 0)) break;
    const double alpha = rz / pq;
    double norm_r = 0;
    for (std::size_t k = 0; k < n; ++k) {
      w[k] += alpha * p[k];
      r[k] -= alpha * q[k];
      norm_r += r[k] * r[k];
    }
    if (norm_r <= 1e-10 * norm_b) break;
    double next = 0;
    for (std::size_t k = 0; k < n; ++k) {
      z[k] = r[k] / diagonal[k];
      next += r[k] * z[k];
    }
    const double beta = next / rz;
    rz = next;
    for (std::size_t k = 0; k < n; ++k) p[k] = z[k] + beta * p[k];
  }
}
}  // namespace

RigAutoWeights compute_rig_auto_weights(const RigWeightSource& source, std::span<const RigWeightBone> bones) {
  RigAutoWeights result;
  if (bones.empty()) { result.problem = "Weights need at least one Bone"; return result; }
  const auto found = coverage_source_bounds(source);
  const Rect bounds = found.value_or(Rect{});
  const double extent = std::max(bounds.width, bounds.height);
  if (!found || !(extent > 0) || !std::isfinite(extent)) { result.problem = "The part has no artwork to weight"; return result; }
  const auto level = std::clamp(std::int32_t(std::ceil(std::log2(extent / kTargetCells))), kPaintFieldMinLevel, kPaintFieldMaxLevel);
  CoverageLattice lattice;
  lattice.cell = paint_field_cell_size(level);
  const double margin = std::max(4 * lattice.cell, 0.05 * extent);
  lattice.i0 = std::int64_t(std::floor((bounds.x - margin) / lattice.cell));
  lattice.j0 = std::int64_t(std::floor((bounds.y - margin) / lattice.cell));
  lattice.columns = std::int32_t(std::int64_t(std::ceil((bounds.x + bounds.width + margin) / lattice.cell)) - lattice.i0 + 1);
  lattice.rows = std::int32_t(std::int64_t(std::ceil((bounds.y + bounds.height + margin) / lattice.cell)) - lattice.j0 + 1);

  std::vector<std::uint8_t> covered(lattice.size(), 0);
  cover_source(lattice, covered, source);
  std::vector<std::size_t> nodes;
  std::vector<std::int32_t> order(lattice.size(), -1);
  for (std::size_t at = 0; at < covered.size(); ++at)
    if (covered[at]) { order[at] = std::int32_t(nodes.size()); nodes.push_back(at); }
  if (nodes.empty()) { result.problem = "The part has no visible artwork to weight"; return result; }

  // Distance to each Bone inside the artwork; parts no Bone reaches use straight distance.
  const auto b_count = bones.size();
  std::vector<std::vector<double>> distance(b_count);
  parallel_work(b_count, nodes.size() * 8, [&](std::size_t b) { distance[b] = geodesic(lattice, covered, bones[b]); });
  for (const auto at : nodes) {
    bool reached = false;
    for (std::size_t b = 0; b < b_count && !reached; ++b) reached = std::isfinite(distance[b][at]);
    if (reached) continue;
    const auto i = std::int32_t(at % std::size_t(lattice.columns)), j = std::int32_t(at / std::size_t(lattice.columns));
    for (std::size_t b = 0; b < b_count; ++b) distance[b][at] = coverage_segment_distance(lattice.at(i, j), bones[b].origin, bones[b].tip);
  }

  // Heat from the nearest Bones (Baran and Popović): (L + H) w_b = H p_b.
  const auto n = nodes.size();
  std::vector<double> heat(n);
  std::vector<std::vector<double>> target(b_count, std::vector<double>(n, 0.0));
  for (std::size_t k = 0; k < n; ++k) {
    double nearest = kInfinity;
    for (std::size_t b = 0; b < b_count; ++b) nearest = std::min(nearest, distance[b][nodes[k]]);
    const double d = std::max(nearest, lattice.cell * 0.5);
    heat[k] = 1 / (d * d);
    std::size_t ties = 0;
    for (std::size_t b = 0; b < b_count; ++b) ties += distance[b][nodes[k]] <= nearest + 1e-9 * lattice.cell;
    for (std::size_t b = 0; b < b_count; ++b)
      if (distance[b][nodes[k]] <= nearest + 1e-9 * lattice.cell) target[b][k] = 1.0 / double(ties);
  }
  std::vector<std::vector<double>> solved(b_count);
  parallel_work(b_count, n * 64, [&](std::size_t b) {
    std::vector<double> rhs(n);
    for (std::size_t k = 0; k < n; ++k) rhs[k] = heat[k] * target[b][k];
    solved[b] = target[b];
    solve_heat(lattice, order, nodes, heat, rhs, solved[b]);
  });

  // Keep the strongest Bones per node, then extend the result over the margin.
  std::vector<std::vector<float>> weights(b_count, std::vector<float>(lattice.size(), 0.0f));
  std::vector<std::pair<double, std::size_t>> ranked(b_count);
  for (std::size_t k = 0; k < n; ++k) {
    for (std::size_t b = 0; b < b_count; ++b) ranked[b] = {std::max(solved[b][k], 0.0), b};
    const auto keep = std::min(kKeptBones, b_count);
    std::partial_sort(ranked.begin(), ranked.begin() + std::ptrdiff_t(keep), ranked.end(), std::greater<>{});
    double total = 0;
    for (std::size_t r = 0; r < keep; ++r) {
      if (ranked[r].first < kSmallestWeight) ranked[r].first = 0;
      total += ranked[r].first;
    }
    if (!(total > 0)) { ranked[0].first = 1; total = 1; }
    for (std::size_t r = 0; r < keep; ++r)
      if (ranked[r].first > 0) weights[ranked[r].second][nodes[k]] = float(ranked[r].first / total);
  }
  std::vector<std::uint8_t> filled = covered;
  std::queue<std::size_t> frontier;
  for (const auto at : nodes) frontier.push(at);
  while (!frontier.empty()) {
    const auto at = frontier.front();
    frontier.pop();
    const auto i = std::int32_t(at % std::size_t(lattice.columns)), j = std::int32_t(at / std::size_t(lattice.columns));
    for (const auto& [di, dj] : std::array<std::array<int, 2>, 8>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}}}) {
      const auto ni = i + di, nj = j + dj;
      if (ni < 0 || nj < 0 || ni >= lattice.columns || nj >= lattice.rows) continue;
      const auto next = lattice.index(ni, nj);
      if (filled[next]) continue;
      filled[next] = 1;
      for (std::size_t b = 0; b < b_count; ++b) weights[b][next] = weights[b][at];
      frontier.push(next);
    }
  }

  // One grid per Bone at the lattice's level, then the coverage; edge values
  // continue to the tile edges.
  result.bones.resize(b_count);
  constexpr auto cells = std::int64_t(kPaintFieldTileCells);
  const auto tile_of = [&](std::int64_t node) { return std::int32_t(paint_field_floor_div(node, cells)); };
  const auto tx0 = tile_of(lattice.i0), tx1 = tile_of(lattice.i0 + lattice.columns - 1);
  const auto ty0 = tile_of(lattice.j0), ty1 = tile_of(lattice.j0 + lattice.rows - 1);
  parallel_work(b_count + 1, lattice.size(), [&](std::size_t b) {
    auto& grid = b < b_count ? result.bones[b] : result.coverage;
    const auto value_at = [&](std::size_t at) { return b < b_count ? double(weights[b][at]) : double(covered[at]); };
    for (auto ty = ty0; ty <= ty1; ++ty)
      for (auto tx = tx0; tx <= tx1; ++tx) {
        PaintFieldTile tile{};
        bool uniform = true;
        for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
          for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
            const auto i = std::clamp<std::int64_t>(std::int64_t(tx) * cells + sx - lattice.i0, 0, lattice.columns - 1);
            const auto j = std::clamp<std::int64_t>(std::int64_t(ty) * cells + sy - lattice.j0, 0, lattice.rows - 1);
            const auto value = paint_field_quantize(value_at(lattice.index(std::int32_t(i), std::int32_t(j))));
            tile[std::size_t(sy * kPaintFieldTileSamples + sx)] = value;
            uniform = uniform && value == tile[0];
          }
        const PaintFieldTileKey key{level, tx, ty};
        if (uniform) {
          if (tile[0] != 0) (void)grid.set_uniform(key, tile[0]);
        } else if (auto* samples = grid.write(key)) {
          *samples = tile;
        }
      }
  });
  return result;
}
}  // namespace vecto::core
