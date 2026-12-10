#include "automata_simulation.hpp"
#include "cloner_placement_evaluator.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <numbers>
#include <limits>
#include <unordered_set>

namespace vecto::core {
double automata_random(std::uint64_t seed, std::uint64_t cell, std::uint64_t tick) noexcept {
  auto x = seed ^ (cell * 0x9e3779b97f4a7c15ULL) ^ (tick * 0xd1b54a32d192ed03ULL);
  x += 0x9e3779b97f4a7c15ULL; x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL; x ^= x >> 31;
  return static_cast<double>(x >> 11) * 0x1.0p-53;
}

AutomataGraph automata_graph(const PointGenerationIntent& layout, const AutomataSettings& settings,
    const ClonerPlacementResult& placements) {
  AutomataGraph graph;
  const auto count = static_cast<std::uint32_t>(placements.transforms.size());
  graph.neighbors.resize(count);
  std::unordered_set<std::uint64_t> edges;
  edges.reserve(std::min(std::size_t{4'000'000}, std::size_t{count} * 4));
  const auto connect = [&](std::uint32_t a, std::uint32_t b) {
    if (a == b || a >= count || b >= count) return;
    const auto edge = (std::uint64_t{std::min(a, b)} << 32) | std::max(a, b);
    if (edges.contains(edge)) return;
    if (edges.size() >= 4'000'000) { graph.warning = "Automata neighbourhood exceeds 8000000 connections"; return; }
    edges.insert(edge);
    graph.neighbors[a].push_back(b); graph.neighbors[b].push_back(a);
  };
  const bool wrap = settings.boundary != 0;
  const auto mode = static_cast<int>(settings.neighborhood);
  const bool grid = layout.cloner_distribution == ClonerDistribution::grid &&
      layout.cloner_area_shape == ClonerAreaShape::none && layout.cloner_area_placement == ClonerAreaPlacement::even;
  if (grid && mode <= 3) {
    const auto width = static_cast<int>(std::max(1u, layout.cloner_grid_count_x));
    const auto height = static_cast<int>(std::max(1u, layout.cloner_grid_count_y));
    // Count Z stacks whole XY layers; a cell also touches the cell directly above and below.
    const auto layers = static_cast<int>(std::max(1u, layout.cloner_grid_count_z));
    const auto layer_size = width * height;
    const bool hex = mode == 3 || (mode == 0 &&
        layout.cloner_grid_odd_row_x_offset != layout.cloner_grid_even_row_x_offset);
    const auto modulo = [](int value, int period) { return (value % period + period) % period; };
    for (std::uint32_t i = 0; i < count; ++i) {
      const int layer = static_cast<int>(i) / layer_size;
      const int cell = static_cast<int>(i) % layer_size;
      const auto base = static_cast<std::uint32_t>(layer * layer_size);
      const int x = cell % width, y = cell / width;
      for (const int dz : {-1, 1}) {
        int nz = layer + dz;
        if (wrap && layers > 2) nz = modulo(nz, layers);
        if (nz >= 0 && nz < layers) connect(i, static_cast<std::uint32_t>(nz * layer_size + cell));
      }
      if (hex && wrap) {
        // An axial torus preserves six reciprocal neighbours even for an odd
        // number of staggered rows. Offset-row modulo alone adds seam edges.
        const bool odd_right = layout.cloner_grid_odd_row_x_offset <= layout.cloner_grid_even_row_x_offset;
        const auto shift = [&](int row) { return (row + (odd_right ? 0 : 1)) / 2; };
        const int q = x - shift(y);
        constexpr int dq[]{1, -1, 0, 0, 1, -1}, dr[]{0, 0, 1, -1, -1, 1};
        for (std::size_t direction = 0; direction < 6; ++direction) {
          const int row = modulo(y + dr[direction], height);
          const int column = modulo(q + dq[direction] + shift(row), width);
          connect(i, base + static_cast<std::uint32_t>(row * width + column));
        }
        continue;
      }
      for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
        if (!dx && !dy) continue;
        if (mode == 2 && dx && dy) continue;
        if (hex && dx && dy) {
          const bool shifted = layout.cloner_grid_odd_row_x_offset == layout.cloner_grid_even_row_x_offset ? y % 2 != 0 :
              (y % 2 == 0 ? layout.cloner_grid_odd_row_x_offset : layout.cloner_grid_even_row_x_offset) >
              (y % 2 == 0 ? layout.cloner_grid_even_row_x_offset : layout.cloner_grid_odd_row_x_offset);
          if (dx != (shifted ? 1 : -1)) continue;
        }
        int nx = x + dx, ny = y + dy;
        if (wrap) { nx = (nx + width) % width; ny = (ny + height) % height; }
        if (nx >= 0 && nx < width && ny >= 0 && ny < height)
          connect(i, base + static_cast<std::uint32_t>(ny * width + nx));
      }
    }
  } else if (mode == 0 && layout.cloner_distribution == ClonerDistribution::radial &&
      layout.cloner_radial_pattern == ClonerRadialPattern::rings && layout.cloner_radial_count) {
    const auto width = layout.cloner_radial_count;
    const auto rows = (count + width - 1) / width;
    const bool closed = std::abs(layout.cloner_radial_end_angle - layout.cloner_radial_start_angle) >= 360.0 - 1e-8;
    using Entry = std::pair<double, std::uint32_t>;
    std::vector<std::vector<Entry>> rings(rows);
    for (std::uint32_t i = 0; i < count; ++i) {
      const auto& p = placements.transforms[i];
      rings[i / width].emplace_back(std::atan2(p.ty, p.tx), i);
      if (i % width) connect(i, i - 1);
      if ((closed || wrap) && i % width == width - 1) connect(i, i - width + 1);
    }
    for (auto& ring : rings) std::ranges::sort(ring);
    for (std::uint32_t row = 0; row < rows; ++row) {
      if (row + 1 == rows && (!wrap || rows < 2)) continue;
      const auto& next = rings[(row + 1) % rows];
      if (next.empty()) continue;
      for (const auto& [angle, i] : rings[row]) {
        auto it = std::ranges::lower_bound(next, Entry{angle, 0});
        connect(i, (it == next.end() ? next.front() : *it).second);
        connect(i, (it == next.begin() ? next.back() : *std::prev(it)).second);
      }
    }
  } else if (count) {
    // Exact spatial neighbours. Sorted-axis pruning avoids an all-pairs matrix;
    // periodic images use the same metric and reciprocal edges as finite domains.
    std::vector<Point> points; points.reserve(count);
    Point low{placements.transforms.front().tx, placements.transforms.front().ty}, high = low;
    for (const auto& p : placements.transforms) {
      points.push_back({p.tx, p.ty}); low.x = std::min(low.x, p.tx); low.y = std::min(low.y, p.ty);
      high.x = std::max(high.x, p.tx); high.y = std::max(high.y, p.ty);
    }
    const bool axis_y = high.y - low.y > high.x - low.x;
    const auto axis = [&](Point p) { return axis_y ? p.y : p.x; };
    std::vector<std::uint32_t> order(count); std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, [&](auto a, auto b) { return std::pair{axis(points[a]), a} < std::pair{axis(points[b]), b}; });
    const Point period{std::max(1e-6, high.x - low.x + std::abs(layout.cloner_area_spacing.x)),
                       std::max(1e-6, high.y - low.y + std::abs(layout.cloner_area_spacing.y))};
    const bool radius = mode == 4 || (mode == 0 && layout.cloner_distribution == ClonerDistribution::grid &&
        layout.cloner_area_placement == ClonerAreaPlacement::even);
    const double distance = mode == 0 ? std::hypot(layout.cloner_area_spacing.x, layout.cloner_area_spacing.y) * 1.001 : settings.radius;
    const auto nearest = static_cast<std::size_t>(mode == 2 ? 4 : mode == 1 ? 8 : settings.neighbors);
    // Clone depth (Position Z) separates otherwise coincident members.
    const auto depth_of = [&](std::uint32_t id) {
      return id < placements.depths.size() ? placements.depths[id].position_z : 0.0;
    };
    for (std::uint32_t i = 0; i < count && !graph.warning; ++i) {
      std::vector<std::pair<double, std::uint32_t>> candidates;
      const int images = wrap ? 1 : 0;
      for (int oy = -images; oy <= images; ++oy) for (int ox = -images; ox <= images; ++ox) {
        const Point query{points[i].x + ox * period.x, points[i].y + oy * period.y};
        auto at = std::ranges::lower_bound(order, axis(query), {}, [&](auto id) { return axis(points[id]); });
        auto right = at, left = at;
        while (right != order.end() || left != order.begin()) {
          const auto rd = right == order.end() ? std::numeric_limits<double>::infinity() : std::abs(axis(points[*right]) - axis(query));
          const auto ld = left == order.begin() ? std::numeric_limits<double>::infinity() : std::abs(axis(points[*std::prev(left)]) - axis(query));
          const double limit = radius ? distance * distance : candidates.size() >= nearest ? candidates.back().first : std::numeric_limits<double>::infinity();
          if (std::min(rd, ld) * std::min(rd, ld) > limit) break;
          const auto j = rd < ld ? *right++ : *--left;
          if (j == i) continue;
          const double d = std::pow(points[j].x - query.x, 2) + std::pow(points[j].y - query.y, 2) +
              std::pow(depth_of(j) - depth_of(i), 2);
          if (d > limit) continue;
          if (radius) connect(i, j);
          else {
            const auto old = std::ranges::find(candidates, j, &std::pair<double, std::uint32_t>::second);
            if (old != candidates.end()) { if (old->first <= d) continue; candidates.erase(old); }
            candidates.emplace_back(d, j); std::ranges::sort(candidates);
            if (candidates.size() > nearest) candidates.pop_back();
          }
        }
      }
      if (!radius) for (const auto& candidate : candidates) connect(i, candidate.second);
    }
  }
  for (auto& neighbors : graph.neighbors) std::ranges::sort(neighbors);
  return graph;
}

double automata_signal(std::uint8_t state, const AutomataSettings& settings) noexcept {
  if (static_cast<int>(settings.rule) == 3) return state / std::max(1.0, settings.states - 1);
  return state == 1 ? 1.0 : 0.0;
}
std::vector<std::uint8_t> automata_seed(const AutomataSettings& settings,
    std::span<const std::uint32_t> identities, std::span<const double> mask) {
  std::vector<std::uint8_t> cells(identities.size());
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const double density = std::clamp(settings.density * (i < mask.size() ? mask[i] : 1.0), 0.0, 1.0);
    if (automata_random(static_cast<std::uint64_t>(settings.seed), identities[i], 0) >= std::min(1.0, density * 2)) continue;
    cells[i] = static_cast<int>(settings.rule) == 3 ? static_cast<std::uint8_t>(1 +
        automata_random(static_cast<std::uint64_t>(settings.seed), identities[i], 1) * (settings.states - 1)) : 1;
    // The midpoint is the fully populated random start. Above it, progressively
    // replace intermediate Cyclic Colour levels with raw signal one.
    if (settings.rule == 3 && automata_random(static_cast<std::uint64_t>(settings.seed), identities[i], 2) < density * 2 - 1)
      cells[i] = static_cast<std::uint8_t>(settings.states - 1);
  }
  return cells;
}
void automata_step(const AutomataGraph& graph, const AutomataSettings& settings,
    std::span<const std::uint32_t> identities, std::uint64_t tick, std::vector<std::uint8_t>& cells,
    std::span<const double> activity, std::span<const double> biases) {
  auto next = cells;
  const auto states = static_cast<unsigned>(settings.states);
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const double probability = settings.probability * (i < activity.size() ? activity[i] : 1.0);
    if (automata_random(static_cast<std::uint64_t>(settings.seed), identities[i], tick + 2) >= probability) continue;
    unsigned alive{}, cyclic{};
    for (const auto j : graph.neighbors[i]) {
      alive += cells[j] == 1;
      cyclic += cells[j] == (cells[i] + 1u) % states;
    }
    const auto state = cells[i];
    switch (static_cast<int>(settings.rule)) {
      case 0: next[i] = static_cast<std::uint8_t>(alive == 3 || (state == 1 && alive == 2)); break;
      case 1: next[i] = state == 0 ? static_cast<std::uint8_t>(alive == 2) : state == 1 ? 2 : 0; break;
      case 2: next[i] = state == 0 ? static_cast<std::uint8_t>(alive == 3) :
          state == 1 && (alive == 2 || alive == 3) ? 1 : static_cast<std::uint8_t>((state + 1u) % states); break;
      case 3: if (cyclic >= settings.threshold) next[i] = static_cast<std::uint8_t>((state + 1u) % states); break;
      case 4: next[i] = state == 0 ? static_cast<std::uint8_t>(alive >= settings.threshold) : static_cast<std::uint8_t>((state + 1u) % states); break;
      case 5: if (alive * 2 != graph.neighbors[i].size()) next[i] = static_cast<std::uint8_t>(alive * 2 > graph.neighbors[i].size()); break;
      default: break;
    }
    // Independent, repeatable steering after the normal rule. A frozen cell still
    // holds its state; the bias changes states, never blends the output signal.
    const double bias = std::clamp(i < biases.size() ? biases[i] : settings.bias, -1.0, 1.0);
    if (bias != 0 && automata_random(static_cast<std::uint64_t>(settings.seed) ^ 0xa0761d6478bd642fULL,
                                   identities[i], tick) < std::abs(bias))
      next[i] = bias < 0 ? 0 : static_cast<std::uint8_t>(settings.rule == 3 ? states - 1 : 1);
  }
  cells.swap(next);
}
}  // namespace vecto::core
