// Quick Select's graph cut brush and Magnetic Lasso's live wire.
#include "smart_pixel_selection_internal.hpp"
#include "graph_cut_segmentation.hpp"

#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>

namespace vecto::application {
namespace {

// Quick Select solves at most this many cells on the long side, so a brush stays
// live at 4K; strokes covering more area solve coarser.
constexpr int kQuickSelectExtent = 384;
// Live wire step cost on a perfect edge; flat areas cost up to 255 more.
constexpr float kWireBaseCost = 24;
// Edges score against this percentile of the layer's gradient magnitudes.
constexpr double kEdgePercentile = .97;

core::PixelRect intersect(core::PixelRect a, core::PixelRect b) {
  const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const int x1 = std::min(a.x + a.width, b.x + b.width), y1 = std::min(a.y + a.height, b.y + b.height);
  return x1 > x0 && y1 > y0 ? core::PixelRect{x0, y0, x1 - x0, y1 - y0} : core::PixelRect{};
}

}  // namespace

core::PixelMask quick_select_pixels(const core::PaintLayerIntent& layer, core::PixelRect domain,
                                    std::span<const core::Point> stroke, double radius, std::stop_token stop) {
  if (stroke.empty() || domain.empty()) return {};
  radius = std::max(.5, radius);
  // The cut runs within a reach around the stroke: wide enough to find the next
  // edges, and rounded, so flat areas grow like a larger brush, not a box.
  double left = stroke[0].x, top = stroke[0].y, right = left, bottom = top;
  for (const auto& p : stroke) {
    left = std::min(left, p.x);
    top = std::min(top, p.y);
    right = std::max(right, p.x);
    bottom = std::max(bottom, p.y);
  }
  const double margin = std::max(32.0, radius * 4);
  const core::PixelRect around{int(std::floor(left - margin)), int(std::floor(top - margin)),
                               int(std::ceil(right - left + 2 * margin)) + 1, int(std::ceil(bottom - top + 2 * margin)) + 1};
  const auto roi = intersect(around, domain);
  if (roi.empty()) return {};
  const auto image = detail::layer_image(layer, roi, kQuickSelectExtent, stop);
  const int w = image->width, h = image->height;
  if (w < 2 || h < 2) return {};
  const double cell_x = double(roi.width) / w, cell_y = double(roi.height) / h;
  const auto cells = std::size_t(w) * std::size_t(h);
  std::vector<std::uint8_t> keep(cells), remove(cells);
  // The brush core is certain; its rim is left for the cut to decide, so a brush
  // touching an edge does not leak across it.
  const double core_x = std::max(.75, radius * .5 / cell_x), core_y = std::max(.75, radius * .5 / cell_y);
  const auto stamp = [&](double cx, double cy) {
    for (int y = std::max(0, int(cy - core_y)); y <= std::min(h - 1, int(cy + core_y)); ++y) {
      for (int x = std::max(0, int(cx - core_x)); x <= std::min(w - 1, int(cx + core_x)); ++x) {
        const double dx = (x + .5 - cx) / core_x, dy = (y + .5 - cy) / core_y;
        if (dx * dx + dy * dy <= 1) keep[std::size_t(y) * std::size_t(w) + std::size_t(x)] = 255;
      }
    }
  };
  core::Point previous = stroke[0];
  for (const auto& p : stroke) {
    const double steps = std::max(1.0, std::ceil(std::hypot((p.x - previous.x) / cell_x, (p.y - previous.y) / cell_y) * 2));
    for (int i = 1; i <= int(steps); ++i) {
      const double t = i / steps;
      stamp((previous.x + (p.x - previous.x) * t - roi.x) / cell_x, (previous.y + (p.y - previous.y) * t - roi.y) / cell_y);
    }
    previous = p;
  }
  stamp((stroke[0].x - roi.x) / cell_x, (stroke[0].y - roi.y) / cell_y);
  // Chamfer distance from the brush core, in cells.
  std::vector<float> distance(cells, std::numeric_limits<float>::max());
  for (std::size_t i = 0; i < cells; ++i)
    if (keep[i]) distance[i] = 0;
  constexpr float diagonal = 1.41421356f;
  const auto at = [&](int px, int py) { return distance[std::size_t(py) * std::size_t(w) + std::size_t(px)]; };
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      auto& d = distance[std::size_t(y) * std::size_t(w) + std::size_t(x)];
      if (x > 0) d = std::min(d, at(x - 1, y) + 1);
      if (y > 0) d = std::min(d, at(x, y - 1) + 1);
      if (x > 0 && y > 0) d = std::min(d, at(x - 1, y - 1) + diagonal);
      if (x + 1 < w && y > 0) d = std::min(d, at(x + 1, y - 1) + diagonal);
    }
  }
  for (int y = h - 1; y >= 0; --y) {
    for (int x = w - 1; x >= 0; --x) {
      auto& d = distance[std::size_t(y) * std::size_t(w) + std::size_t(x)];
      if (x + 1 < w) d = std::min(d, at(x + 1, y) + 1);
      if (y + 1 < h) d = std::min(d, at(x, y + 1) + 1);
      if (x + 1 < w && y + 1 < h) d = std::min(d, at(x + 1, y + 1) + diagonal);
      if (x > 0 && y + 1 < h) d = std::min(d, at(x - 1, y + 1) + diagonal);
    }
  }
  // Colors like the brushed ones start selected and clearly different ones start
  // as background; the cut then settles the outline on edges. Neither is fixed,
  // so smooth gradients do not leave a hard color threshold behind.
  const auto distinct = detail::distinct_from_background(w, h, image->rgb, keep);
  std::vector<std::uint8_t> similar(cells);
  for (std::size_t i = 0; i < cells; ++i) similar[i] = distinct[i] ? 0 : 255;
  if (stop.stop_requested()) return {};
  const auto labels = detail::graph_cut_segment(w, h, image->rgb, keep, remove, 2, similar);
  // Flat areas grow only as far as the brush reaches, with a rounded,
  // antialiased edge, like a larger brush.
  const float reach = float(margin / std::max(cell_x, cell_y));
  std::vector<float> grid(cells);
  for (std::size_t i = 0; i < cells; ++i)
    grid[i] = labels[i] || keep[i] ? std::clamp(reach - distance[i], -1.f, 1.f) : -1.f;
  return detail::signed_grid_mask(grid, w, h, roi, stop);
}

namespace {

// Premultiplied sRGB and alpha, so outlines against transparency are edges too.
std::array<int, 4> premultiplied(const std::array<std::uint8_t, 4>& rgba) {
  return {int(unsigned(rgba[0]) * rgba[3] / 255U), int(unsigned(rgba[1]) * rgba[3] / 255U),
          int(unsigned(rgba[2]) * rgba[3] / 255U), int(rgba[3])};
}

// Sobel magnitude over four channels of a row-major grid, in 1/12 steps (max ~2900).
std::uint8_t sobel(const std::vector<std::array<int, 4>>& grid, std::size_t width, std::size_t x, std::size_t y) {
  const auto at = [&](std::size_t px, std::size_t py, std::size_t c) { return grid[py * width + px][c]; };
  int sum = 0;
  for (std::size_t c = 0; c < 4; ++c) {
    const int gx = at(x + 1, y - 1, c) + 2 * at(x + 1, y, c) + at(x + 1, y + 1, c) - at(x - 1, y - 1, c) -
                   2 * at(x - 1, y, c) - at(x - 1, y + 1, c);
    const int gy = at(x - 1, y + 1, c) + 2 * at(x, y + 1, c) + at(x + 1, y + 1, c) - at(x - 1, y - 1, c) -
                   2 * at(x, y - 1, c) - at(x + 1, y - 1, c);
    sum += gx * gx + gy * gy;
  }
  return std::uint8_t(std::min(255.0, std::sqrt(double(sum)) / 12));
}

// The layer's edge contrast from at most 256 x 256 single-pixel samples: the
// gradient percentile that counts as a full edge. Step edges measure the same
// at any spacing, so the sample scales every map of the layer.
int edge_reference(const core::PaintLayerIntent& layer, core::PixelRect source, std::stop_token stop) {
  if (source.empty()) return 255;
  const int spacing = std::max(1, int(std::ceil(std::max(source.width, source.height) / 256.0)));
  const auto width = std::size_t((source.width + spacing - 1) / spacing) + 2;
  const auto height = std::size_t((source.height + spacing - 1) / spacing) + 2;
  std::vector<std::array<int, 4>> grid(width * height);
  const auto tile_of = [](int p) { return p >= 0 ? p / core::kPaintTileSize : (p + 1) / core::kPaintTileSize - 1; };
  for (std::size_t gy = 1; gy + 1 < height; ++gy) {
    core::check_pixel_selection_work(source, stop);
    const int y = source.y + int(gy - 1) * spacing, ty = tile_of(y);
    const core::PaintTile* tile = nullptr;
    int cached = std::numeric_limits<int>::min();
    for (std::size_t gx = 1; gx + 1 < width; ++gx) {
      const int x = source.x + int(gx - 1) * spacing;
      if (const int tx = tile_of(x); tx != cached) {
        cached = tx;
        const auto found = layer.tiles.find({tx, ty});
        tile = found == layer.tiles.end() ? nullptr : found->second.get();
      }
      if (!tile) continue;
      const auto index = std::size_t(y - ty * core::kPaintTileSize) * core::kPaintTileSize +
                         std::size_t(x - cached * core::kPaintTileSize);
      grid[gy * width + gx] = premultiplied(core::paint_tile_rgba8(*tile, index));
    }
  }
  // The margin repeats the edge samples, as the maps clamp at the domain's edges.
  for (std::size_t y = 1; y + 1 < height; ++y) {
    grid[y * width] = grid[y * width + 1];
    grid[y * width + width - 1] = grid[y * width + width - 2];
  }
  std::copy_n(grid.begin() + std::ptrdiff_t(width), width, grid.begin());
  std::copy_n(grid.end() - std::ptrdiff_t(2 * width), width, grid.end() - std::ptrdiff_t(width));
  std::array<std::size_t, 256> histogram{};
  for (std::size_t y = 1; y + 1 < height; ++y)
    for (std::size_t x = 1; x + 1 < width; ++x) ++histogram[sobel(grid, width, x, y)];
  std::size_t nonzero = 0;
  for (std::size_t level = 1; level < 256; ++level) nonzero += histogram[level];
  int strongest = 0, reference = 255;
  for (int level = 255; level > 0 && !strongest; --level)
    if (histogram[std::size_t(level)]) strongest = level;
  std::size_t seen = 0;
  for (int level = 255; level > 0; --level) {
    seen += histogram[std::size_t(level)];
    if (double(seen) >= double(nonzero) * (1 - kEdgePercentile)) {
      reference = level;
      break;
    }
  }
  // Texture must not pass for edges where real edges are rare.
  return std::max({reference, 2, strongest / 4});
}

}  // namespace

EdgeCostMap::EdgeCostMap(core::PaintLayerIntent layer, core::PixelRect source, int step, int reference)
    : layer_(std::move(layer)), source_(source), step_(std::max(1, step)), reference_(std::max(1, reference)) {
  domain_ = source_.empty() ? core::PixelRect{} : core::PixelRect{0, 0, (source_.width + step_ - 1) / step_,
                                                                   (source_.height + step_ - 1) / step_};
  tiles_x_ = (domain_.width + kTile - 1) / kTile;
  tiles_y_ = (domain_.height + kTile - 1) / kTile;
  tiles_.resize(std::size_t(tiles_x_) * std::size_t(tiles_y_));
}

EdgeCostMap::~EdgeCostMap() = default;

core::Point EdgeCostMap::to_cells(core::Point layer) const noexcept {
  return {(layer.x - source_.x) / step_, (layer.y - source_.y) / step_};
}

core::Point EdgeCostMap::to_layer(core::Point cell) const noexcept {
  return {cell.x * step_ + source_.x, cell.y * step_ + source_.y};
}

const EdgeCostMap& EdgeCostMap::fine() const {
  if (step_ == 1) return *this;
  if (!fine_) fine_ = std::make_unique<EdgeCostMap>(layer_, source_, 1, reference_);
  return *fine_;
}

std::uint8_t EdgeCostMap::at(int x, int y) const {
  if (!domain_.contains(x, y)) return 255;
  const auto* cells = tile(x / kTile, y / kTile);
  return cells[std::size_t(y % kTile) * kTile + std::size_t(x % kTile)];
}

const std::uint8_t* EdgeCostMap::tile(int tx, int ty) const {
  auto& slot = tiles_[std::size_t(ty) * std::size_t(tiles_x_) + std::size_t(tx)];
  if (slot) return slot.get();
  // The tile's cells plus a one-cell margin (clamped at the domain's edges),
  // each the exact average of the layer pixels it covers.
  constexpr int n = kTile + 2;
  const int cx0 = tx * kTile - 1, cy0 = ty * kTile - 1;
  const auto clamp_cell = [](int c, int size) { return std::clamp(c, 0, size - 1); };
  const int first_x = clamp_cell(cx0, domain_.width), last_x = clamp_cell(cx0 + n - 1, domain_.width);
  const int first_y = clamp_cell(cy0, domain_.height), last_y = clamp_cell(cy0 + n - 1, domain_.height);
  const core::PixelRect pixels{source_.x + first_x * step_, source_.y + first_y * step_,
                               std::min((last_x + 1) * step_, source_.width) - first_x * step_,
                               std::min((last_y + 1) * step_, source_.height) - first_y * step_};
  std::vector<std::array<int, 4>> cell_sums(std::size_t(last_x - first_x + 1) * std::size_t(last_y - first_y + 1));
  const auto row = std::size_t(last_x - first_x + 1);
  detail::for_each_layer_pixel(layer_, pixels, {}, [&](int x, int y, const std::array<std::uint8_t, 4>& rgba) {
    const auto color = premultiplied(rgba);
    auto& sum = cell_sums[std::size_t((y - source_.y) / step_ - first_y) * row + std::size_t((x - source_.x) / step_ - first_x)];
    for (std::size_t c = 0; c < 4; ++c) sum[c] += color[c];
  });
  // Pixels without a tile are transparent, so every cell divides by its full area.
  const int area = step_ * step_;
  std::vector<std::array<int, 4>> grid(std::size_t(n) * n);
  for (int y = 0; y < n; ++y)
    for (int x = 0; x < n; ++x) {
      const auto cx = std::size_t(clamp_cell(cx0 + x, domain_.width) - first_x);
      const auto cy = std::size_t(clamp_cell(cy0 + y, domain_.height) - first_y);
      const auto& sum = cell_sums[cy * row + cx];
      for (std::size_t c = 0; c < 4; ++c) grid[std::size_t(y) * n + std::size_t(x)][c] = sum[c] / area;
    }
  slot = std::make_unique<std::uint8_t[]>(std::size_t(kTile) * kTile);
  for (int y = 0; y < kTile; ++y)
    for (int x = 0; x < kTile; ++x) {
      const int magnitude = sobel(grid, n, std::size_t(x + 1), std::size_t(y + 1));
      slot[std::size_t(y) * kTile + std::size_t(x)] = std::uint8_t(255 - std::min(255, magnitude * 255 / reference_));
    }
  return slot.get();
}

std::shared_ptr<const EdgeCostMap> edge_cost_map(const core::PaintLayerIntent& layer, core::PixelRect domain,
                                                 std::stop_token stop, int step) {
  core::check_pixel_selection_work(domain, stop);
  return std::make_shared<const EdgeCostMap>(layer, domain, step, edge_reference(layer, domain, stop));
}

core::Point snap_to_edge(const EdgeCostMap& map, core::Point point, double radius) {
  const int cx = int(std::floor(point.x)), cy = int(std::floor(point.y));
  const int r = std::clamp(int(std::ceil(radius)), 0, 128);
  int best_cost = 128;  // weaker than this is not an edge worth snapping to
  double best_distance = std::numeric_limits<double>::max();
  std::optional<core::Point> best;
  for (int y = cy - r; y <= cy + r; ++y) {
    for (int x = cx - r; x <= cx + r; ++x) {
      const double distance = std::hypot(x + .5 - point.x, y + .5 - point.y);
      if (distance > radius + .5 || !map.domain().contains(x, y)) continue;
      const int cost = map.at(x, y);
      if (cost < best_cost || (cost == best_cost && best && distance < best_distance)) {
        best_cost = cost;
        best_distance = distance;
        best = core::Point{x + .5, y + .5};
      }
    }
  }
  return best.value_or(point);
}

std::vector<core::Point> live_wire_path(const EdgeCostMap& map, core::Point from, core::Point to, std::stop_token stop,
                                        std::span<const core::Point> trail, double band) {
  const auto domain = map.domain();
  if (domain.empty()) return {from, to};
  const auto clamp_x = [&](double x) { return std::clamp(int(std::floor(x)), domain.x, domain.x + domain.width - 1); };
  const auto clamp_y = [&](double y) { return std::clamp(int(std::floor(y)), domain.y, domain.y + domain.height - 1); };
  const int sx = clamp_x(from.x), sy = clamp_y(from.y), tx = clamp_x(to.x), ty = clamp_y(to.y);
  // A corridor around the straight line keeps the search proportional to the
  // segment: the wire may bend away from it by a third of its length.
  const double length = std::hypot(double(tx - sx), double(ty - sy));
  const bool traced = !trail.empty() && band > 0;
  const double reach = traced ? band : std::max(16.0, length * .35);
  double x0 = std::min(sx, tx), y0 = std::min(sy, ty), x1 = std::max(sx, tx), y1 = std::max(sy, ty);
  for (const auto& p : trail) {
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
    x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  const auto window = intersect({int(std::floor(x0 - reach)), int(std::floor(y0 - reach)),
                                 int(std::ceil(x1 - x0 + 2 * reach)) + 2, int(std::ceil(y1 - y0 + 2 * reach)) + 2},
                                domain);
  const auto w = std::size_t(window.width), h = std::size_t(window.height);
  // Traced: the cells within `band` of the trail, the start and the target.
  std::vector<std::uint8_t> allowed;
  if (traced) {
    allowed.assign(w * h, 0);
    std::vector<core::Point> line{{sx + .5, sy + .5}};
    line.insert(line.end(), trail.begin(), trail.end());
    line.push_back({tx + .5, ty + .5});
    for (std::size_t s = 0; s + 1 < line.size(); ++s) {
      const auto a = line[s], b = line[s + 1];
      const double dx = b.x - a.x, dy = b.y - a.y, squared = dx * dx + dy * dy;
      const int bx0 = std::max(window.x, int(std::floor(std::min(a.x, b.x) - band)));
      const int by0 = std::max(window.y, int(std::floor(std::min(a.y, b.y) - band)));
      const int bx1 = std::min(window.x + window.width - 1, int(std::ceil(std::max(a.x, b.x) + band)));
      const int by1 = std::min(window.y + window.height - 1, int(std::ceil(std::max(a.y, b.y) + band)));
      for (int y = by0; y <= by1; ++y)
        for (int x = bx0; x <= bx1; ++x) {
          const double px = x + .5 - a.x, py = y + .5 - a.y;
          const double t = squared > 0 ? std::clamp((px * dx + py * dy) / squared, 0.0, 1.0) : 0.0;
          if (std::hypot(px - t * dx, py - t * dy) <= band)
            allowed[std::size_t(y - window.y) * w + std::size_t(x - window.x)] = 1;
        }
    }
  }
  const auto inside = [&](int x, int y) {
    if (!window.contains(x, y)) return false;
    if (traced) return allowed[std::size_t(y - window.y) * w + std::size_t(x - window.x)] != 0;
    if (length < 1) return true;
    const double ux = (tx - sx) / length, uy = (ty - sy) / length;
    const double along = std::clamp((x - sx) * ux + (y - sy) * uy, 0.0, length);
    return std::hypot(x - (sx + ux * along), y - (sy + uy * along)) <= reach;
  };
  const auto index = [&](int x, int y) { return std::size_t(y - window.y) * w + std::size_t(x - window.x); };
  std::vector<float> distance(w * h, std::numeric_limits<float>::max());
  std::vector<std::int32_t> parent(w * h, -1);
  using Entry = std::pair<float, std::uint32_t>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
  distance[index(sx, sy)] = 0;
  queue.push({0.f, std::uint32_t(index(sx, sy))});
  const auto target = index(tx, ty);
  std::size_t visited = 0;
  while (!queue.empty()) {
    const auto [d, node] = queue.top();
    queue.pop();
    if (d > distance[node]) continue;
    if (node == target) break;
    if ((++visited & 4095) == 0 && stop.stop_requested()) return {};
    const int x = window.x + int(node % w), y = window.y + int(node / w);
    for (int k = 0; k < 8; ++k) {
      static constexpr std::array<int, 8> dx{1, 1, 0, -1, -1, -1, 0, 1}, dy{0, 1, 1, 1, 0, -1, -1, -1};
      const int nx = x + dx[std::size_t(k)], ny = y + dy[std::size_t(k)];
      if (!inside(nx, ny)) continue;
      const float step = (kWireBaseCost + map.at(nx, ny)) * ((k & 1) ? 1.41421356f : 1.f);
      const auto next = index(nx, ny);
      if (d + step < distance[next]) {
        distance[next] = d + step;
        parent[next] = std::int32_t(node);
        queue.push({d + step, std::uint32_t(next)});
      }
    }
  }
  std::vector<core::Point> path;
  for (auto node = std::int64_t(target); node >= 0; node = parent[std::size_t(node)]) {
    path.push_back({window.x + double(std::size_t(node) % w) + .5, window.y + double(std::size_t(node) / w) + .5});
    if (std::size_t(node) == index(sx, sy)) break;
  }
  if (path.empty() || std::hypot(path.back().x - (sx + .5), path.back().y - (sy + .5)) > .1) return {from, to};
  std::ranges::reverse(path);
  // Straight runs keep only their ends.
  std::vector<core::Point> simplified;
  for (const auto& p : path) {
    if (simplified.size() >= 2) {
      const auto& a = simplified[simplified.size() - 2];
      const auto& b = simplified.back();
      if (std::abs((b.x - a.x) * (p.y - b.y) - (b.y - a.y) * (p.x - b.x)) < 1e-9) {
        simplified.back() = p;
        continue;
      }
    }
    simplified.push_back(p);
  }
  return simplified;
}

}  // namespace vecto::application
