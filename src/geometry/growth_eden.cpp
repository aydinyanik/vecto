#include "growth_internal.hpp"

#include <array>
#include <unordered_set>

namespace vecto::geometry::growth {

void eden(State& s, const std::vector<Point>& points) {
  const auto& p = s.settings;
  static constexpr std::array<Cell, 4> directions{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
  const auto neighbor = [](Cell a, Cell b) { return Cell{a.x + b.x, a.y + b.y}; };
  std::unordered_set<Cell, CellHash> occupied, pending;
  std::vector<Cell> cells, frontier;
  const auto cap = static_cast<std::size_t>(p.node_limit);
  for (const auto point : points) {
    const Cell cell{static_cast<std::int64_t>(std::floor(point.x / p.cell_size)),
                    static_cast<std::int64_t>(std::floor(point.y / p.cell_size))};
    if (occupied.insert(cell).second) cells.push_back(cell);
    if (cells.size() == cap) break;
  }
  const auto expand = [&](Cell cell) {
    for (auto offset : directions) {
      const auto adjacent = neighbor(cell, offset);
      if (!occupied.contains(adjacent) && pending.insert(adjacent).second) frontier.push_back(adjacent);
    }
  };
  for (auto cell : cells) expand(cell);
  for (std::size_t step = 0; step < p.iterations && cells.size() < cap && !frontier.empty(); ++step) {
    if (!s.tick()) break;
    const auto chosen = std::min(frontier.size() - 1, static_cast<std::size_t>(s.random.next() * frontier.size()));
    const auto cell = frontier[chosen];
    const Point center{(cell.x + 0.5) * p.cell_size, (cell.y + 0.5) * p.cell_size};
    if (s.random.next() >= s.field("growth.rate", p.rate, center, step, 0, 1)) continue;
    frontier[chosen] = frontier.back(); frontier.pop_back(); pending.erase(cell);
    occupied.insert(cell); cells.push_back(cell); expand(cell);
  }
  // Emit only the exposed boundary; internal cell seams never become geometry.
  for (const auto cell : cells) {
    const double x = cell.x * p.cell_size, y = cell.y * p.cell_size, z = p.cell_size;
    const std::array<Point, 4> vertices{{{x + z, y}, {x + z, y + z}, {x, y + z}, {x, y}}};
    for (std::size_t i = 0; i < 4; ++i)
      if (!occupied.contains(neighbor(cell, directions[i]))) s.edge(vertices[i], vertices[(i + 1) % 4]);
  }
}

} // namespace vecto::geometry::growth
