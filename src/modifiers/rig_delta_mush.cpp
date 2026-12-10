#include "rig_delta_mush.hpp"

#include "vecto/core/paint_field.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace vecto::core {
namespace {
// Grid nodes per radius, and at most this many nodes per side: a large part with
// a small radius smooths on a coarser grid instead of growing without bound.
constexpr double kCellsPerRadius = 4;
constexpr std::int32_t kMaximumSide = 129;
constexpr int kMaximumPasses = 64;
// Rings of uncovered nodes that take their covered neighbours' correction, so
// artwork edges between grid nodes interpolate a full correction.
constexpr int kFillRings = 2;

Point add(Point a, Point b) noexcept { return {a.x + b.x, a.y + b.y}; }
Point sub(Point a, Point b) noexcept { return {a.x - b.x, a.y - b.y}; }
Point mul(Point a, double s) noexcept { return {a.x * s, a.y * s}; }
double cross(Point a, Point b) noexcept { return a.x * b.y - a.y * b.x; }
Point rotated(Point a, double angle) noexcept {
  const double c = std::cos(angle), s = std::sin(angle);
  return {a.x * c - a.y * s, a.x * s + a.y * c};
}

struct Lattice final {
  std::int32_t columns{}, rows{};
  [[nodiscard]] bool inside(std::int32_t i, std::int32_t j) const noexcept {
    return i >= 0 && j >= 0 && i < columns && j < rows;
  }
  [[nodiscard]] std::size_t at(std::int32_t i, std::int32_t j) const noexcept {
    return std::size_t(j) * std::size_t(columns) + std::size_t(i);
  }
};

// Masked binomial passes along columns, then rows: a covered node averages
// itself (twice) with its covered neighbours, so a uniform or affine field stays
// unchanged inside the coverage and shrinks only at its edges, which the rest
// deltas restore.
void smooth(std::vector<Point>& points, const std::vector<std::uint8_t>& covered, const Lattice& grid, int passes) {
  std::vector<Point> next(points.size());
  for (int pass = 0; pass < passes; ++pass)
    for (const auto [di, dj] : std::array<std::array<std::int32_t, 2>, 2>{{{1, 0}, {0, 1}}}) {
      for (std::int32_t j = 0; j < grid.rows; ++j)
        for (std::int32_t i = 0; i < grid.columns; ++i) {
          const auto n = grid.at(i, j);
          if (!covered[n]) { next[n] = points[n]; continue; }
          Point sum = mul(points[n], 2);
          double weight = 2;
          for (const std::int32_t side : {-1, 1})
            if (grid.inside(i + side * di, j + side * dj))
              if (const auto m = grid.at(i + side * di, j + side * dj); covered[m]) {
                sum = add(sum, points[m]);
                weight += 1;
              }
          next[n] = mul(sum, 1 / weight);
        }
      points.swap(next);
    }
}

// The change of a smoothed grid per column and per row at a node, from its
// covered neighbours; a missing direction is the other one turned a quarter.
std::optional<std::array<Point, 2>> frame(const std::vector<Point>& points, const std::vector<std::uint8_t>& covered,
                                          const Lattice& grid, std::int32_t i, std::int32_t j) {
  const auto n = grid.at(i, j);
  const auto axis = [&](std::int32_t di, std::int32_t dj) -> std::optional<Point> {
    const bool forward = grid.inside(i + di, j + dj) && covered[grid.at(i + di, j + dj)];
    const bool back = grid.inside(i - di, j - dj) && covered[grid.at(i - di, j - dj)];
    if (forward && back) return mul(sub(points[grid.at(i + di, j + dj)], points[grid.at(i - di, j - dj)]), 0.5);
    if (forward) return sub(points[grid.at(i + di, j + dj)], points[n]);
    if (back) return sub(points[n], points[grid.at(i - di, j - dj)]);
    return std::nullopt;
  };
  auto u = axis(1, 0), v = axis(0, 1);
  if (!u && !v) return std::nullopt;
  if (!u) u = Point{v->y, -v->x};
  if (!v) v = Point{-u->y, u->x};
  return std::array{*u, *v};
}
}  // namespace

Point RigMushField::sample(Point rest) const noexcept {
  if (columns < 2 || rows < 2) return {};
  const double u = std::clamp((rest.x - origin.x) / cell, 0.0, double(columns - 1));
  const double v = std::clamp((rest.y - origin.y) / cell, 0.0, double(rows - 1));
  const auto i = std::min(std::int32_t(u), columns - 2), j = std::min(std::int32_t(v), rows - 2);
  const double fx = u - i, fy = v - j;
  const auto at = [&](std::int32_t x, std::int32_t y) { return correction[std::size_t(y) * std::size_t(columns) + std::size_t(x)]; };
  const Point top = add(mul(at(i, j), 1 - fx), mul(at(i + 1, j), fx));
  const Point bottom = add(mul(at(i, j + 1), 1 - fx), mul(at(i + 1, j + 1), fx));
  return add(mul(top, 1 - fy), mul(bottom, fy));
}

std::shared_ptr<const RigMushField> build_rig_mush_field(Rect domain, double radius, const PaintFieldGrid& coverage,
                                                         const std::function<Point(Point)>& skin) {
  if (!(radius > 0) || !std::isfinite(radius) || !std::isfinite(domain.x) || !std::isfinite(domain.y) ||
      !(domain.width >= 0) || !(domain.height >= 0) || !std::isfinite(domain.width) || !std::isfinite(domain.height))
    return {};
  auto field = std::make_shared<RigMushField>();
  field->origin = {domain.x, domain.y};
  field->cell = std::max(radius / kCellsPerRadius, std::max(domain.width, domain.height) / double(kMaximumSide - 1));
  const double cell = field->cell;
  field->columns = std::max(2, std::int32_t(std::ceil(domain.width / cell)) + 1);
  field->rows = std::max(2, std::int32_t(std::ceil(domain.height / cell)) + 1);
  const Lattice grid{field->columns, field->rows};
  const auto nodes = std::size_t(grid.columns) * std::size_t(grid.rows);

  // A covered coverage sample covers every node its interpolation reaches.
  std::vector<std::uint8_t> covered(nodes, coverage.empty() ? 1 : 0);
  for (const auto& [key, node] : coverage.sorted()) {
    const double reach = paint_field_cell_size(key.level);
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy)
      for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
        if (!(node->at(sx, sy) > 0)) continue;
        const Point p{(double(key.x) * kPaintFieldTileCells + sx) * reach, (double(key.y) * kPaintFieldTileCells + sy) * reach};
        const auto i0 = std::max<std::int32_t>(0, std::int32_t(std::floor((p.x - reach - domain.x) / cell)));
        const auto j0 = std::max<std::int32_t>(0, std::int32_t(std::floor((p.y - reach - domain.y) / cell)));
        const auto i1 = std::min<std::int32_t>(grid.columns - 1, std::int32_t(std::ceil((p.x + reach - domain.x) / cell)));
        const auto j1 = std::min<std::int32_t>(grid.rows - 1, std::int32_t(std::ceil((p.y + reach - domain.y) / cell)));
        for (auto j = j0; j <= j1; ++j)
          for (auto i = i0; i <= i1; ++i) covered[grid.at(i, j)] = 1;
      }
  }

  std::vector<Point> rest(nodes), posed(nodes);
  for (std::int32_t j = 0; j < grid.rows; ++j)
    for (std::int32_t i = 0; i < grid.columns; ++i) {
      const auto n = grid.at(i, j);
      rest[n] = {domain.x + i * cell, domain.y + j * cell};
      posed[n] = covered[n] ? skin(rest[n]) : rest[n];
    }
  // Binomial passes spread like a Gaussian of variance passes / 2 cells²; the
  // smoothing reaches about two deviations, the radius.
  const double deviation = radius / (2 * cell);
  const int passes = std::clamp(int(std::lround(2 * deviation * deviation)), 1, kMaximumPasses);
  auto rest_smooth = rest, posed_smooth = posed;
  smooth(rest_smooth, covered, grid, passes);
  smooth(posed_smooth, covered, grid, passes);

  // The rest delta, in the smoothed rest frame, rides on the smoothed pose. A
  // folded pose frame keeps only the turn of its column direction.
  field->correction.assign(nodes, Point{});
  std::vector<std::uint8_t> known(covered);
  for (std::int32_t j = 0; j < grid.rows; ++j)
    for (std::int32_t i = 0; i < grid.columns; ++i) {
      const auto n = grid.at(i, j);
      if (!covered[n]) continue;
      const Point delta = sub(rest[n], rest_smooth[n]);
      const auto rest_frame = frame(rest_smooth, covered, grid, i, j);
      const auto posed_frame = frame(posed_smooth, covered, grid, i, j);
      Point restored = delta;
      if (rest_frame && posed_frame) {
        const auto& [ru, rv] = *rest_frame;
        const auto& [pu, pv] = *posed_frame;
        const double rest_det = cross(ru, rv), posed_det = cross(pu, pv);
        if (std::abs(rest_det) > 1e-12 && posed_det * rest_det > 0) {
          const double a = cross(delta, rv) / rest_det, b = cross(ru, delta) / rest_det;
          restored = add(mul(pu, a), mul(pv, b));
        } else {
          restored = rotated(delta, std::atan2(pu.y, pu.x) - std::atan2(ru.y, ru.x));
        }
      }
      field->correction[n] = sub(add(posed_smooth[n], restored), posed[n]);
    }
  for (int ring = 0; ring < kFillRings; ++ring) {
    auto next = known;
    for (std::int32_t j = 0; j < grid.rows; ++j)
      for (std::int32_t i = 0; i < grid.columns; ++i) {
        const auto n = grid.at(i, j);
        if (known[n]) continue;
        Point sum{};
        int count = 0;
        for (std::int32_t dj = -1; dj <= 1; ++dj)
          for (std::int32_t di = -1; di <= 1; ++di)
            if ((di || dj) && grid.inside(i + di, j + dj) && known[grid.at(i + di, j + dj)]) {
              sum = add(sum, field->correction[grid.at(i + di, j + dj)]);
              ++count;
            }
        if (count) {
          field->correction[n] = mul(sum, 1.0 / count);
          next[n] = 1;
        }
      }
    known.swap(next);
  }
  return field;
}
}  // namespace vecto::core
