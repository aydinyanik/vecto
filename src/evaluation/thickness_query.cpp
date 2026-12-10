#include "thickness_query.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto::core::thickness {
namespace {
constexpr std::size_t kTile = 16;

Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point operator*(double s, Point a) { return {s * a.x, s * a.y}; }
double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
double cross(Point a, Point b) { return a.x * b.y - a.y * b.x; }
double length(Point a) { return std::hypot(a.x, a.y); }

double segment_distance(Point p, Point a, Point b) {
  const Point d = b - a;
  const double u = std::clamp(dot(p - a, d) / std::max(dot(d, d), 1e-300), 0.0, 1.0);
  return length(p - a - u * d);
}

// Nonzero winding at every pixel centre of one row: each edge crossing the row
// line adds its direction to the pixels before the crossing (suffix sum).
void row_inside(const Medial& medial, const Grid& grid, std::size_t row, std::uint8_t* out) {
  const Point base = grid.origin + (double(row) + 0.5) * grid.y_step;
  const double scale = dot(grid.x_step, grid.x_step);
  std::vector<int> delta(grid.width + 1, 0);
  for (const auto& e : medial.edges) {
    const double da = cross(grid.x_step, e.a - base), db = cross(grid.x_step, e.b - base);
    if ((da >= 0) == (db >= 0)) continue;
    const Point hit = e.a + (da / (da - db)) * (e.b - e.a);
    const double s = dot(hit - base, grid.x_step) / scale;
    const auto k = std::size_t(std::clamp(std::ceil(s - 0.5), 0.0, double(grid.width)));
    delta[k] += db > da ? 1 : -1;
  }
  int sum = 0;
  for (std::size_t i = grid.width; i-- > 0;) {
    sum += delta[i + 1];
    out[i] = sum != 0 ? 1 : 0;
  }
}
}  // namespace

bool inside(const Medial& medial, Point p) noexcept {
  int winding = 0;
  for (const auto& e : medial.edges) {
    if ((e.a.y <= p.y && e.b.y > p.y) || (e.b.y <= p.y && e.a.y > p.y)) {
      const double x = e.a.x + (p.y - e.a.y) * (e.b.x - e.a.x) / (e.b.y - e.a.y);
      if (x > p.x) winding += e.b.y > e.a.y ? 1 : -1;
    }
  }
  return winding != 0;
}

double thickness_at(const Medial& medial, Point p) noexcept {
  if (medial.pieces.empty() || !inside(medial, p)) return 0;
  double best = 0;
  for (const auto& piece : medial.pieces) {
    if (piece.hmax <= best) break;   // descending: nothing later can win
    if (segment_distance(p, piece.c0, piece.c2) > piece.reach) continue;
    best = std::max(best, evaluate_record(medial.records[piece.record], piece.lo, piece.hi, p));
  }
  return 2 * best;
}

std::vector<float> thickness_grid(const Medial& medial, const Grid& grid) {
  const std::size_t pixels = grid.width * grid.height;
  std::vector<float> result(pixels, 0.F);
  if (pixels == 0 || medial.pieces.empty()) return result;
  std::vector<std::uint8_t> mask(pixels);
  parallel_work(grid.height, grid.height * medial.edges.size(), [&](std::size_t row) {
    row_inside(medial, grid, row, mask.data() + row * grid.width);
  });
  const std::size_t columns = (grid.width + kTile - 1) / kTile, rows = (grid.height + kTile - 1) / kTile;
  const double half = double(kTile) / 2;
  const double tile_reach = std::max(length(half * grid.x_step + half * grid.y_step), length(half * grid.x_step - half * grid.y_step));
  parallel_work(columns * rows, pixels * 64, [&](std::size_t tile) {
    const std::size_t x0 = (tile % columns) * kTile, y0 = (tile / columns) * kTile;
    const std::size_t w = std::min(kTile, grid.width - x0), h = std::min(kTile, grid.height - y0);
    std::array<Point, kTile * kTile> points{};
    std::array<double, kTile * kTile> best{};
    std::array<std::uint16_t, kTile * kTile> active{};
    std::size_t count = 0;
    for (std::size_t j = 0; j < h; ++j)
      for (std::size_t i = 0; i < w; ++i) {
        const std::size_t index = (y0 + j) * grid.width + x0 + i;
        if (!mask[index]) continue;
        points[count] = grid.origin + (double(x0 + i) + 0.5) * grid.x_step + (double(y0 + j) + 0.5) * grid.y_step;
        active[count++] = std::uint16_t(j * kTile + i);
      }
    if (count == 0) return;
    const Point center = grid.origin + (double(x0) + half) * grid.x_step + (double(y0) + half) * grid.y_step;
    double tile_min = 0;
    for (const auto& piece : medial.pieces) {
      if (piece.hmax <= tile_min) break;   // descending: nothing later can raise any pixel
      if (segment_distance(center, piece.c0, piece.c2) > piece.reach + tile_reach) continue;
      const auto& record = medial.records[piece.record];
      double minimum = std::numeric_limits<double>::infinity();
      for (std::size_t k = 0; k < count; ++k) {
        if (best[k] < piece.hmax) best[k] = std::max(best[k], evaluate_record(record, piece.lo, piece.hi, points[k]));
        minimum = std::min(minimum, best[k]);
      }
      tile_min = minimum;
    }
    for (std::size_t k = 0; k < count; ++k) {
      const std::size_t j = active[k] / kTile, i = active[k] % kTile;
      result[(y0 + j) * grid.width + x0 + i] = float(2 * best[k]);
    }
  });
  if (!grid.extend_edges) return result;
  std::vector<float> extended = result;
  parallel_work(grid.height, pixels, [&](std::size_t j) {
    for (std::size_t i = 0; i < grid.width; ++i) {
      if (mask[j * grid.width + i]) continue;
      float best = 0;
      for (std::size_t y = j ? j - 1 : 0; y <= std::min(j + 1, grid.height - 1); ++y)
        for (std::size_t x = i ? i - 1 : 0; x <= std::min(i + 1, grid.width - 1); ++x)
          if (mask[y * grid.width + x]) best = std::max(best, result[y * grid.width + x]);
      extended[j * grid.width + i] = best;
    }
  });
  return extended;
}

}  // namespace vecto::core::thickness
