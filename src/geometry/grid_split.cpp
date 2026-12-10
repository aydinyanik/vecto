#include "vecto/geometry/grid_split.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::geometry {
namespace {
using namespace core;

std::uint64_t hash(std::uint64_t value) {
  value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
  value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
  return value ^ (value >> 31U);
}

double random(std::uint64_t key, std::uint32_t seed, unsigned channel) {
  return double(hash(key ^ (std::uint64_t(seed) << 32U) ^
      (0x9e3779b97f4a7c15ULL * (channel + 1))) >> 11U) * 0x1.0p-53;
}

CanonicalPath rectangle(Rect bounds) {
  const double x = bounds.x, y = bounds.y;
  const double right = x + bounds.width, bottom = y + bounds.height;
  CanonicalPath path;
  path.bounds = bounds;
  path.elements = {{PathVerb::move, {{{x, y}, {}, {}}}},
      {PathVerb::line, {{{right, y}, {}, {}}}},
      {PathVerb::line, {{{right, bottom}, {}, {}}}},
      {PathVerb::line, {{{x, bottom}, {}, {}}}}, {PathVerb::close, {}}};
  return path;
}

std::array<Rect, 4> children(Rect r, double x, double y) {
  return {{{r.x, r.y, x, y}, {r.x + x, r.y, r.width - x, y},
      {r.x, r.y + y, x, r.height - y},
      {r.x + x, r.y + y, r.width - x, r.height - y}}};
}
}  // namespace

GridCells make_nested_grid_cells(const core::GenerateModifierIntent& intent,
    const GenerateEvaluationContext& context, std::size_t max_cells,
    const GridCellRefinement& refine_boundary) {
  GridCells result;
  const std::size_t roots = std::size_t(intent.columns) * intent.rows;
  if (roots == 0 || roots > max_cells) { result.overflow = true; return result; }
  struct Candidate {
    Rect bounds, target, reference;
    std::uint64_t root{}, branch{1};
    std::uint32_t depth{};
    double reveal{1.0};
  };
  std::vector<Candidate> pending;
  pending.reserve(roots);
  const double width = intent.grid_width / intent.columns;
  const double height = intent.grid_height / intent.rows;
  // Reverse push gives row-major roots and child order with a bounded DFS stack.
  for (std::size_t i = roots; i-- > 0;) {
    const Rect bounds{-intent.grid_width * .5 + width * (i % intent.columns),
        -intent.grid_height * .5 + height * (i / intent.columns), width, height};
    pending.push_back({bounds, bounds, bounds, i + 1});
  }
  const double minimum = std::max(1.0, intent.grid_min_cell_size);
  while (!pending.empty()) {
    const auto cell = pending.back(); pending.pop_back();
    const auto key = (cell.root << 18U) | cell.branch;
    const auto sample_index = static_cast<std::uint32_t>(hash(key));
    const Point center{cell.reference.x + cell.reference.width * .5,
                       cell.reference.y + cell.reference.height * .5};
    const auto sample = [&](std::string_view property, double base) {
      const double value = context.value(property, base, center, sample_index);
      return std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : base;
    };
    const double progress = cell.reveal * sample(kGridSplitProgress, intent.grid_split_progress);
    // Reserve one leaf for every pending cell. At the budget, retain the parent
    // instead of discarding the entire grid and exposing the unsplit source.
    const bool split = result.cells.size() + pending.size() + 4 <= max_cells &&
        progress > 0 && cell.depth < std::min(intent.grid_depth, kMaximumGridDepth) &&
        cell.target.width >= minimum * 2 && cell.target.height >= minimum * 2 &&
        (random(key, intent.seed, 0) < sample(kGridDetail, intent.grid_detail) ||
            (refine_boundary && refine_boundary({rectangle(cell.target), key, cell.depth})));
    if (!split) {
      result.cells.push_back({rectangle(cell.bounds), key, cell.depth});
      continue;
    }
    const double bias = sample(kGridSplitBias, intent.grid_split_bias);
    const double x = std::clamp(cell.target.width *
        (.5 + (random(key, intent.seed, 1) - .5) * .5 * bias), minimum, cell.target.width - minimum);
    const double y = std::clamp(cell.target.height *
        (.5 + (random(key, intent.seed, 2) - .5) * .5 * bias), minimum, cell.target.height - minimum);
    const auto target = children(cell.target, x, y);
    // Each cut travels from a seeded parent edge to its final ratio. Descendants
    // inherit both the moving bounds and reveal, so they emerge continuously
    // rather than appearing at full size as a parent starts to open.
    const double moving_x = cell.bounds.width * std::lerp(random(key, intent.seed, 3) < .5 ? 0.0 : 1.0,
        x / cell.target.width, progress);
    const double moving_y = cell.bounds.height * std::lerp(random(key, intent.seed, 4) < .5 ? 0.0 : 1.0,
        y / cell.target.height, progress);
    const auto actual = children(cell.bounds, moving_x, moving_y);
    const auto reference = children(cell.reference, cell.reference.width * .5, cell.reference.height * .5);
    for (unsigned i = 4; i-- > 0;)
      if (actual[i].width > 0 && actual[i].height > 0)
        pending.push_back({actual[i], target[i], reference[i], cell.root, cell.branch * 4 + i,
            cell.depth + 1, progress});
  }
  return result;
}

}  // namespace vecto::geometry
