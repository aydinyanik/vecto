#include "vecto/core/paint_layer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

namespace vecto::core {
namespace {

std::int64_t floor_div(std::int64_t value, std::int64_t step) noexcept {
  const auto quotient = value / step;
  return quotient * step > value ? quotient - 1 : quotient;
}

}  // namespace

PaintTileMap resample_paint_tiles(const PaintTileMap& tiles, PaintPixelFormat format,
                                  double from_density, double to_density) {
  if (tiles.empty() || !(from_density > 0) || !(to_density > 0)) return {};
  const double ratio = to_density / from_density;
  std::set<PaintTileKey> targets;
  for (const auto& [key, tile] : tiles) {
    // Destination tiles covering this source tile, one pixel of filter reach wider.
    const auto x0 = floor_div(std::int64_t(std::floor((double(key.x) * kPaintTileSize - 1) * ratio)), kPaintTileSize);
    const auto x1 = floor_div(std::int64_t(std::ceil((double(key.x + 1) * kPaintTileSize + 1) * ratio)), kPaintTileSize);
    const auto y0 = floor_div(std::int64_t(std::floor((double(key.y) * kPaintTileSize - 1) * ratio)), kPaintTileSize);
    const auto y1 = floor_div(std::int64_t(std::ceil((double(key.y + 1) * kPaintTileSize + 1) * ratio)), kPaintTileSize);
    for (auto y = y0; y <= y1; ++y)
      for (auto x = x0; x <= x1; ++x)
        if (std::abs(x) < kPaintTileCoordinateLimit && std::abs(y) < kPaintTileCoordinateLimit) {
          targets.insert({std::int32_t(x), std::int32_t(y)});
          // Bound destination work, including filter reach, before allocating pixels.
          if (targets.size() > kMaximumPaintTiles)
            throw std::length_error("Resampled Paint Layer exceeds the tile limit");
        }
  }
  const PaintTile* cached{};
  PaintTileKey cached_key{std::numeric_limits<std::int32_t>::min(), 0};
  const auto source = [&](std::int64_t x, std::int64_t y) -> PaintPixel {
    const PaintTileKey key{std::int32_t(floor_div(x, kPaintTileSize)), std::int32_t(floor_div(y, kPaintTileSize))};
    if (!(key == cached_key)) {
      const auto found = tiles.find(key);
      cached = found == tiles.end() ? nullptr : found->second.get();
      cached_key = key;
    }
    if (!cached) return {};
    return cached->pixel(std::size_t(y - std::int64_t(key.y) * kPaintTileSize) * kPaintTileSize +
                         std::size_t(x - std::int64_t(key.x) * kPaintTileSize));
  };
  PaintTileMap result;
  for (const auto& key : targets) {
    PaintTile tile(format);
    bool painted{};
    for (int py = 0; py < kPaintTileSize; ++py)
      for (int px = 0; px < kPaintTileSize; ++px) {
        // Pixel centres map through the density ratio; premultiplied channels blend linearly.
        const double sx = (double(key.x) * kPaintTileSize + px + .5) / ratio - .5;
        const double sy = (double(key.y) * kPaintTileSize + py + .5) / ratio - .5;
        const auto ix = std::int64_t(std::floor(sx)), iy = std::int64_t(std::floor(sy));
        const float fx = float(sx - double(ix)), fy = float(sy - double(iy));
        const auto a = source(ix, iy), b = source(ix + 1, iy), c = source(ix, iy + 1), d = source(ix + 1, iy + 1);
        PaintPixel value{};
        for (std::size_t channel = 0; channel < 4; ++channel) {
          const float top = a[channel] + (b[channel] - a[channel]) * fx;
          const float bottom = c[channel] + (d[channel] - c[channel]) * fx;
          value[channel] = top + (bottom - top) * fy;
        }
        if (value[3] <= 0) continue;
        tile.set_pixel(std::size_t(py) * kPaintTileSize + std::size_t(px), value);
        painted = true;
      }
    if (painted && !tile.empty()) result.emplace(key, std::make_shared<const PaintTile>(std::move(tile)));
  }
  return result;
}

}  // namespace vecto::core
