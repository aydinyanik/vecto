#include "vecto/core/content_aware_fill.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

// Content-Aware Fill's layer I/O: the work area decoded from tiles, and the fill
// written back as a separate patch layer or blended into the layer's own tiles.
namespace vecto::core {
namespace {
constexpr int S = kPaintTileSize;
int tile_coord(int p) { return p >= 0 ? p / S : (p + 1) / S - 1; }

PixelRect intersect(PixelRect a, PixelRect b) noexcept {
  const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const int x1 = std::min(a.x + a.width, b.x + b.width), y1 = std::min(a.y + a.height, b.y + b.height);
  return x1 > x0 && y1 > y0 ? PixelRect{x0, y0, x1 - x0, y1 - y0} : PixelRect{};
}

std::vector<PaintTileKey> keys_touching(PixelRect r) {
  std::vector<PaintTileKey> keys;
  if (r.empty()) return keys;
  for (int y = tile_coord(r.y); y <= tile_coord(r.y + r.height - 1); ++y)
    for (int x = tile_coord(r.x); x <= tile_coord(r.x + r.width - 1); ++x) keys.push_back({x, y});
  return keys;
}

const PaintTile* find_tile(const PaintTileMap& tiles, PaintTileKey key) {
  const auto found = tiles.find(key);
  return found == tiles.end() ? nullptr : found->second.get();
}

struct TileResult final {
  std::shared_ptr<PaintTile> tile;
  bool remove{};
};

// Calls `write(tile_index, fill, coverage)` for each selected pixel of a tile
// that the fill covers; returns the inclusive changed rectangle, or x1 < 0.
template <class Write>
std::array<int, 4> visit_selected(PaintTileKey key, const ContentFillImage& filled, const PixelMask& mask, Write&& write) {
  std::array<int, 4> changed{S, S, -1, -1};
  const auto r = intersect(intersect(filled.rect, mask.bounds()), {key.x * S, key.y * S, S, S});
  for (int y = r.y; y < r.y + r.height; ++y)
    for (int x = r.x; x < r.x + r.width; ++x) {
      const auto coverage = mask.at(x, y);
      if (!coverage) continue;
      const auto& fill = filled.pixels[std::size_t(y - filled.rect.y) * std::size_t(filled.rect.width) + std::size_t(x - filled.rect.x)];
      const int lx = x - key.x * S, ly = y - key.y * S;
      write(std::size_t(ly) * S + std::size_t(lx), fill, float(coverage) / 255.F);
      changed = {std::min(changed[0], lx), std::min(changed[1], ly), std::max(changed[2], lx), std::max(changed[3], ly)};
    }
  return changed;
}

PaintTileMap merge(PaintTileMap tiles, const std::vector<PaintTileKey>& keys, std::vector<TileResult>& results, std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Content-Aware Fill canceled");
  for (std::size_t t = 0; t < keys.size(); ++t) {
    if (results[t].remove) tiles.erase(keys[t]);
    else if (results[t].tile) tiles[keys[t]] = std::move(results[t].tile);
  }
  if (tiles.size() > kMaximumPaintTiles) throw std::runtime_error("Content-Aware Fill exceeds the Paint Layer tile limit");
  return tiles;
}
}  // namespace

ContentFillImage paint_layer_window(const PaintLayerIntent& layer, PixelRect rect) {
  check_pixel_selection_work(rect);
  ContentFillImage image{rect, std::vector<PaintPixel>(std::size_t(rect.width) * std::size_t(rect.height))};
  for (const auto key : keys_touching(rect)) {
    const auto* tile = find_tile(layer.tiles, key);
    if (!tile) continue;
    const auto r = intersect(rect, {key.x * S, key.y * S, S, S});
    for (int y = r.y; y < r.y + r.height; ++y)
      for (int x = r.x; x < r.x + r.width; ++x) {
        const auto i = std::size_t(y - key.y * S) * S + std::size_t(x - key.x * S);
        if (!tile->transparent(i))
          image.pixels[std::size_t(y - rect.y) * std::size_t(rect.width) + std::size_t(x - rect.x)] = tile->pixel(i);
      }
  }
  return image;
}

PaintTileMap content_fill_patch(const ContentFillImage& filled, const PixelMask& mask, PaintPixelFormat format, std::stop_token stop) {
  const auto keys = keys_touching(intersect(filled.rect, mask.bounds()));
  std::vector<TileResult> results(keys.size());
  parallel_work(keys.size(), keys.size() * kPaintTilePixels, [&](std::size_t t) {
    if (stop.stop_requested()) return;
    auto tile = std::make_shared<PaintTile>(format);
    bool any = false;
    const auto changed = visit_selected(keys[t], filled, mask, [&](std::size_t i, const PaintPixel& fill, float coverage) {
      if (!(fill[3] * coverage > 0)) return;
      tile->set_pixel(i, {fill[0] * coverage, fill[1] * coverage, fill[2] * coverage, fill[3] * coverage});
      any = true;
    });
    if (!any || tile->empty()) return;
    tile->stamp_revision(0, changed);
    results[t].tile = std::move(tile);
  });
  return merge({}, keys, results, stop);
}

PaintTileMap content_fill_in_place(const PaintLayerIntent& layer, const ContentFillImage& filled, const PixelMask& mask,
                                   std::stop_token stop) {
  const auto keys = keys_touching(intersect(filled.rect, mask.bounds()));
  std::vector<TileResult> results(keys.size());
  parallel_work(keys.size(), keys.size() * kPaintTilePixels, [&](std::size_t t) {
    if (stop.stop_requested()) return;
    const auto* source = find_tile(layer.tiles, keys[t]);
    auto tile = source ? std::make_shared<PaintTile>(*source) : std::make_shared<PaintTile>(layer.format);
    const auto changed = visit_selected(keys[t], filled, mask, [&](std::size_t i, const PaintPixel& fill, float coverage) {
      const auto old = tile->pixel(i);
      PaintPixel blended;
      for (std::size_t c = 0; c < 4; ++c) blended[c] = old[c] + (fill[c] - old[c]) * coverage;
      tile->set_pixel(i, blended);
    });
    if (changed[2] < 0) return;
    tile->stamp_revision(source ? source->revision().id : 0, changed);
    results[t].remove = tile->empty();
    if (!results[t].remove || source) results[t].tile = std::move(tile);
  });
  return merge(layer.tiles, keys, results, stop);
}

}  // namespace vecto::core
