#include "vecto/core/paint_alpha_protect.hpp"

#include <algorithm>
#include <cstring>
#include <span>

namespace vecto::core {
namespace {

void protect_rgba8(const PaintTile* before, PaintTile& after, std::size_t index) noexcept {
  const auto* edited = after.bytes().data() + index * 4;
  const std::uint8_t kept = before ? before->bytes()[index * 4 + 3] : 0;
  if (edited[3] == kept) return;
  if (kept == 0) {
    after.set_rgba8(index, {});
    return;
  }
  if (edited[3] == 0) {
    const auto* old = before->bytes().data() + index * 4;
    after.set_rgba8(index, {old[0], old[1], old[2], old[3]});
    return;
  }
  // Straight color: the edit's color shows at the old opacity.
  after.set_rgba8(index, {edited[0], edited[1], edited[2], kept});
}

void protect_rgba16f(const PaintTile* before, PaintTile& after, std::size_t index) noexcept {
  const auto alpha_bytes = [index](const PaintTile& tile) {
    std::uint16_t half{};
    std::memcpy(&half, tile.bytes().data() + index * 8 + 6, 2);
    return half;
  };
  const std::uint16_t kept = before ? alpha_bytes(*before) : 0;
  if (alpha_bytes(after) == kept) return;
  const PaintPixel old = before ? before->pixel(index) : PaintPixel{};
  if (old[3] <= 0.F) {
    after.set_pixel(index, {});
    return;
  }
  const PaintPixel edited = after.pixel(index);
  if (edited[3] <= 0.F) {
    after.set_bytes(index, std::span(before->bytes()).subspan(index * 8, 8));
    return;
  }
  // Premultiplied color: rescale the edit's color to the old opacity.
  const float scale = old[3] / edited[3];
  after.set_pixel(index, {edited[0] * scale, edited[1] * scale, edited[2] * scale, old[3]});
}

}  // namespace

void protect_paint_alpha(const PaintTile* before, PaintTile& after, const std::array<int, 4>& rect) noexcept {
  if (before && before->format() != after.format()) return;
  const int x0 = std::max(rect[0], 0), y0 = std::max(rect[1], 0);
  const int x1 = std::min(rect[2], kPaintTileSize - 1), y1 = std::min(rect[3], kPaintTileSize - 1);
  const bool bytes8 = after.format() == PaintPixelFormat::rgba8;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      if (bytes8) {
        protect_rgba8(before, after, index);
      } else {
        protect_rgba16f(before, after, index);
      }
    }
  }
}

PaintTileMap protect_paint_alpha(const PaintTileMap& before, const PaintTileMap& after) {
  constexpr std::array<int, 4> kWhole{0, 0, kPaintTileSize - 1, kPaintTileSize - 1};
  PaintTileMap result;
  for (const auto& [key, tile] : after) {
    const auto found = before.find(key);
    // Nothing showed here, so nothing may appear.
    if (found == before.end()) continue;
    if (tile == found->second) {
      result.emplace(key, tile);
      continue;
    }
    PaintTile protected_tile = *tile;
    protect_paint_alpha(found->second.get(), protected_tile, kWhole);
    result.emplace(key, std::make_shared<const PaintTile>(std::move(protected_tile)));
  }
  // A tile the edit removed keeps its pixels.
  for (const auto& [key, tile] : before)
    if (!after.contains(key)) result.emplace(key, tile);
  return result;
}

PaintIndexTileMap protect_index_coverage(const PaintIndexTileMap& before, const PaintIndexTileMap& after) {
  PaintIndexTileMap result;
  for (const auto& [key, tile] : after) {
    const auto found = before.find(key);
    if (found == before.end()) continue;
    if (tile == found->second) {
      result.emplace(key, tile);
      continue;
    }
    const auto& old = *found->second;
    PaintIndexTile protected_tile = *tile;
    for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
      const auto kept = old.coverage(i);
      if (kept == 0) {
        protected_tile.set(i, 0, 0);
      } else if (tile->slot(i) == 0) {
        protected_tile.set(i, old.slot(i), kept);
      } else {
        protected_tile.set(i, tile->slot(i), kept);
      }
    }
    result.emplace(key, std::make_shared<const PaintIndexTile>(std::move(protected_tile)));
  }
  for (const auto& [key, tile] : before)
    if (!after.contains(key)) result.emplace(key, tile);
  return result;
}

}  // namespace vecto::core
