#include "vecto/core/pixel_selection_refine_edge.hpp"

#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::core {
namespace {

float srgb_to_linear(std::uint8_t value) {
  const float c = value / 255.F;
  return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
}

struct FieldTile final {
  PaintFieldTileKey key;
  std::optional<PaintFieldTile> samples;
  bool full{};
};

}  // namespace

PaintFieldGrid pixel_mask_paint_field(const PixelMask& mask, double density, std::stop_token stop) {
  PaintFieldGrid grid;
  if (mask.empty() || !std::isfinite(density) || density <= 0) return grid;
  const auto b = mask.bounds();
  // Local units are layer pixels / density; one cell per pixel when the tile budget allows.
  auto level = std::clamp(int(std::floor(std::log2(1.0 / density))), kPaintFieldMinLevel, kPaintFieldMaxLevel);
  int tx0{}, ty0{}, tx1{}, ty1{};
  while (true) {
    const double extent = paint_field_tile_extent(level) * density;  // layer pixels per tile
    tx0 = int(std::floor(b.x / extent));
    ty0 = int(std::floor(b.y / extent));
    tx1 = int(std::floor((b.x + b.width) / extent));
    ty1 = int(std::floor((b.y + b.height) / extent));
    const auto count = std::size_t(tx1 - tx0 + 1) * std::size_t(ty1 - ty0 + 1);
    if (count <= kMaxPaintFieldTiles || level >= kPaintFieldMaxLevel) break;
    ++level;
  }
  const double pixels_per_cell = paint_field_cell_size(level) * density;
  const int columns = tx1 - tx0 + 1;
  std::vector<FieldTile> tiles(std::size_t(columns) * std::size_t(ty1 - ty0 + 1));
  parallel_work(tiles.size(), tiles.size() * kPaintFieldTileSamples * kPaintFieldTileSamples, [&](std::size_t index) {
    if (stop.stop_requested()) return;
    auto& tile = tiles[index];
    tile.key = {level, tx0 + int(index % std::size_t(columns)), ty0 + int(index / std::size_t(columns))};
    PaintFieldTile samples{};
    bool empty = true, full = true;
    for (int sy = 0; sy < kPaintFieldTileSamples; ++sy) {
      for (int sx = 0; sx < kPaintFieldTileSamples; ++sx) {
        const double px = (double(tile.key.x) * kPaintFieldTileCells + sx) * pixels_per_cell;
        const double py = (double(tile.key.y) * kPaintFieldTileCells + sy) * pixels_per_cell;
        const auto value = paint_field_quantize(mask.sample(px, py));
        samples[std::size_t(sy * kPaintFieldTileSamples + sx)] = value;
        empty = empty && value == 0;
        full = full && value == 65535;
      }
    }
    if (full) tile.full = true;
    else if (!empty) tile.samples = samples;
  });
  check_pixel_selection_work({}, stop);
  for (const auto& tile : tiles) {
    if (tile.full) (void)grid.set_uniform(tile.key, 65535);
    else if (tile.samples) {
      if (auto* written = grid.write(tile.key)) *written = *tile.samples;
    }
  }
  return grid;
}

PaintTileMap refine_edge_layer_pixels(const PaintLayerIntent& layer, const PixelMask& mask, PixelRect rect,
                                      std::span<const std::uint8_t> foreground, double decontaminate,
                                      std::stop_token stop) {
  auto lifted = lift_selected_pixels(layer, mask, stop);
  const auto amount = float(std::clamp(decontaminate, 0.0, 1.0));
  const auto expected = std::size_t(std::max(rect.width, 0)) * std::size_t(std::max(rect.height, 0)) * 4;
  if (amount <= 0 || rect.empty() || foreground.size() != expected) return lifted;
  for (auto& [key, shared] : lifted) {
    check_pixel_selection_work(rect, stop);
    auto tile = std::make_shared<PaintTile>(*shared);
    bool changed = false;
    for (int y = 0; y < kPaintTileSize; ++y) {
      for (int x = 0; x < kPaintTileSize; ++x) {
        const int px = key.x * kPaintTileSize + x, py = key.y * kPaintTileSize + y;
        const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
        if (!rect.contains(px, py) || tile->transparent(index)) continue;
        auto pixel = tile->pixel(index);
        const float alpha = pixel[3];
        const auto* f = foreground.data() + (std::size_t(py - rect.y) * std::size_t(rect.width) + std::size_t(px - rect.x)) * 4;
        for (int c = 0; c < 3; ++c) {
          const float straight = pixel[std::size_t(c)] / alpha;
          pixel[std::size_t(c)] = (straight + (srgb_to_linear(f[c]) - straight) * amount) * alpha;
        }
        tile->set_pixel(index, pixel);
        changed = true;
      }
    }
    if (!changed) continue;
    tile->stamp_revision(0, {0, 0, kPaintTileSize - 1, kPaintTileSize - 1});
    shared = std::move(tile);
  }
  return lifted;
}

}  // namespace vecto::core
