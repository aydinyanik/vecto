#include "vecto/core/paint_field_raster.hpp"

#include "vecto/core/paint_field_brush.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace vecto::core {
namespace {

static_assert(kPaintTileSize % kPaintFieldTileCells == 0, "raster tiles hold whole grid tiles");
constexpr int kGridTilesPerRasterTile = kPaintTileSize / kPaintFieldTileCells;

int floor_div(int value, int divisor) { return static_cast<int>(paint_field_floor_div(value, divisor)); }

// The raster tiles around one raster tile, so corner samples read pixels
// without a map lookup each.
class RasterWindow final {
 public:
  RasterWindow(const PaintTileMap& raster, PaintTileKey center) : center_(center) {
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const auto found = raster.find({center.x + dx, center.y + dy});
        tiles_[std::size_t((dy + 1) * 3 + dx + 1)] = found == raster.end() ? nullptr : found->second.get();
      }
  }
  // The value at pixel (x, y): its alpha, zero where no tile is stored.
  [[nodiscard]] float value(int x, int y) const {
    const int tx = floor_div(x, kPaintTileSize), ty = floor_div(y, kPaintTileSize);
    const int wx = tx - center_.x + 1, wy = ty - center_.y + 1;
    if (wx < 0 || wy < 0 || wx > 2 || wy > 2) return 0;
    const auto* tile = tiles_[std::size_t(wy * 3 + wx)];
    if (!tile) return 0;
    const auto index = std::size_t(y - ty * kPaintTileSize) * kPaintTileSize + std::size_t(x - tx * kPaintTileSize);
    return std::clamp(tile->pixel(index)[3], 0.F, 1.F);
  }

 private:
  PaintTileKey center_;
  std::array<const PaintTile*, 9> tiles_{};
};

// A grid tile's 33 x 33 corner samples from a raster at its level: each corner
// is the average of the four pixels around it.
PaintFieldTile corner_samples(const RasterWindow& raster, int tx, int ty) {
  PaintFieldTile samples{};
  for (int sy = 0; sy < kPaintFieldTileSamples; ++sy) {
    for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
      const int x = tx * kPaintFieldTileCells + sx, y = ty * kPaintFieldTileCells + sy;
      const double value = (raster.value(x - 1, y - 1) + raster.value(x, y - 1) + raster.value(x - 1, y) +
                            raster.value(x, y)) / 4.0;
      samples[std::size_t(sy * kPaintFieldTileSamples + sx)] = paint_field_quantize(value);
    }
  }
  return samples;
}

// Removes the tiles finer than `level` inside grid tile `key`.
void erase_finer(PaintFieldGrid& grid, const PaintFieldTileKey& key) {
  for (const auto level : std::vector<std::int32_t>(grid.levels())) {
    if (level >= key.level) break;
    const int shift = key.level - level;
    if (shift <= 6) {
      const int count = 1 << shift;
      for (int y = 0; y < count; ++y)
        for (int x = 0; x < count; ++x) {
          const PaintFieldTileKey finer{level, key.x * count + x, key.y * count + y};
          if (grid.find(finer)) grid.erase(finer);
        }
      continue;
    }
    // Very fine tiles are few: find them among the stored ones instead.
    const double extent = paint_field_tile_extent(key.level);
    for (const auto& [finer, node] : grid.sorted()) {
      if (finer.level != level) continue;
      const double fine = paint_field_tile_extent(level);
      const double x = finer.x * fine, y = finer.y * fine;
      if (x >= key.x * extent && x < (key.x + 1) * extent && y >= key.y * extent && y < (key.y + 1) * extent)
        grid.erase(finer);
    }
  }
}

}  // namespace

std::int32_t paint_field_raster_level(double pixels_per_local_unit) noexcept {
  if (!std::isfinite(pixels_per_local_unit) || pixels_per_local_unit <= 0) return 0;
  const auto level = std::lround(std::log2(1.0 / pixels_per_local_unit));
  return std::clamp(static_cast<std::int32_t>(level), kPaintFieldMinLevel, kPaintFieldMaxLevel);
}

PaintTileMap paint_field_raster_tiles(const PaintFieldGrid& grid, std::int32_t level, PixelRect rect, std::stop_token stop) {
  PaintTileMap tiles;
  const auto bounds = grid.bounds();
  if (!bounds || rect.empty()) return tiles;
  const double cell = paint_field_cell_size(level);
  // Only raster tiles inside both the rectangle and the painted bounds.
  const int x0 = std::max(floor_div(rect.x, kPaintTileSize), int(std::floor(bounds->x / cell / kPaintTileSize)));
  const int y0 = std::max(floor_div(rect.y, kPaintTileSize), int(std::floor(bounds->y / cell / kPaintTileSize)));
  const int x1 = std::min(floor_div(rect.x + rect.width - 1, kPaintTileSize),
                          int(std::floor((bounds->x + bounds->width) / cell / kPaintTileSize)));
  const int y1 = std::min(floor_div(rect.y + rect.height - 1, kPaintTileSize),
                          int(std::floor((bounds->y + bounds->height) / cell / kPaintTileSize)));
  if (x1 < x0 || y1 < y0) return tiles;
  const int columns = x1 - x0 + 1;
  const auto count = std::size_t(columns) * std::size_t(y1 - y0 + 1);
  std::vector<std::shared_ptr<PaintTile>> results(count);
  parallel_work(count, count * kPaintTilePixels, [&](std::size_t index) {
    if (stop.stop_requested()) return;
    const int tx = x0 + int(index % std::size_t(columns)), ty = y0 + int(index / std::size_t(columns));
    auto tile = std::make_shared<PaintTile>(PaintPixelFormat::rgba16f);
    bool painted = false;
    for (int y = 0; y < kPaintTileSize; ++y) {
      for (int x = 0; x < kPaintTileSize; ++x) {
        const Point center{(tx * kPaintTileSize + x + .5) * cell, (ty * kPaintTileSize + y + .5) * cell};
        const auto value = float(sample_paint_field_grid(grid, center));
        if (value <= 0) continue;
        tile->set_pixel(std::size_t(y) * kPaintTileSize + std::size_t(x), {value, value, value, value});
        painted = true;
      }
    }
    if (!painted) return;
    tile->stamp_revision(0, {0, 0, kPaintTileSize - 1, kPaintTileSize - 1});
    results[index] = std::move(tile);
  });
  check_pixel_selection_work({}, stop);
  for (std::size_t index = 0; index < count; ++index)
    if (results[index])
      tiles.emplace(PaintTileKey{x0 + int(index % std::size_t(columns)), y0 + int(index / std::size_t(columns))},
                    std::move(results[index]));
  return tiles;
}

bool write_paint_field_raster(PaintFieldGrid& grid, std::int32_t level, const PaintTileMap& before, const PaintTileMap& after,
                              PaintTileKey changed, std::set<PaintFieldTileKey>& written) {
  bool complete = true;
  const RasterWindow old_values(before, changed), new_values(after, changed);
  for (int gy = -1; gy <= kGridTilesPerRasterTile; ++gy) {
    for (int gx = -1; gx <= kGridTilesPerRasterTile; ++gx) {
      const int tx = changed.x * kGridTilesPerRasterTile + gx, ty = changed.y * kGridTilesPerRasterTile + gy;
      const auto samples = corner_samples(new_values, tx, ty);
      if (samples == corner_samples(old_values, tx, ty)) continue;
      const PaintFieldTileKey key{level, tx, ty};
      erase_finer(grid, key);
      const bool uniform = std::ranges::all_of(samples, [&](std::uint16_t value) { return value == samples[0]; });
      if (uniform) complete = grid.set_uniform(key, samples[0]) && complete;
      else if (auto* tile = grid.write(key)) *tile = samples;
      else complete = false;
      written.insert(key);
    }
  }
  return complete;
}

void simplify_paint_field(PaintFieldGrid& grid, std::set<PaintFieldTileKey> written) {
  if (written.empty()) return;
  PaintFieldBrushStroke stroke(grid, PaintFieldBrushMode::paint, paint_field_cell_size(kPaintFieldMinLevel));
  stroke.simplify_tiles(std::move(written));
  grid = stroke.grid();
}

}  // namespace vecto::core
