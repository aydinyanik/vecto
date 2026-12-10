#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <mutex>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr int S = kPaintTileSize;
int tile_coord(int p) { return p >= 0 ? p / S : (p + 1) / S - 1; }

// One entry's color: straight sRGB bytes (rgba8) and linear straight floats.
struct EntryPaint {
  std::array<std::uint8_t, 4> straight{};
  PaintPixel linear{};
};
std::vector<EntryPaint> entry_paints(const PaintIndexedColor& indexed) {
  std::vector<EntryPaint> paints;
  paints.reserve(indexed.entries.size());
  for (const auto& entry : indexed.entries) {
    const auto c = color_in_space(entry.color, ColorSpace::linear_srgb);
    const PaintPixel linear{float(c.red), float(c.green), float(c.blue), float(std::clamp(c.alpha, 0.0, 1.0))};
    paints.push_back({PaintTile::encode_rgba8({linear[0], linear[1], linear[2], 1}, .5F), linear});
  }
  return paints;
}

struct ResolveKey {
  const PaintIndexTile* tile;
  std::uint64_t palette;
  PaintPixelFormat format;
  friend auto operator<=>(const ResolveKey&, const ResolveKey&) = default;
};
struct ResolveCache {
  std::mutex mutex;
  std::map<ResolveKey, std::pair<std::weak_ptr<const PaintIndexTile>, std::shared_ptr<const PaintTile>>> tiles;
};
ResolveCache& resolve_cache() {
  static ResolveCache cache;
  return cache;
}

std::shared_ptr<const PaintTile> resolve_tile(const PaintIndexTile& source, const std::vector<EntryPaint>& paints,
                                              PaintPixelFormat format) {
  auto tile = std::make_shared<PaintTile>(format);
  for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
    const auto slot = source.slot(i);
    if (!slot || slot > paints.size()) continue;
    const auto& paint = paints[slot - 1];
    const float coverage = source.coverage(i) / 255.F * paint.linear[3];
    if (format == PaintPixelFormat::rgba8) {
      auto bytes = paint.straight;
      bytes[3] = std::uint8_t(std::lround(coverage * 255.F));
      if (bytes[3]) tile->set_rgba8(i, bytes);
    } else {
      tile->set_pixel(i, {paint.linear[0] * coverage, paint.linear[1] * coverage, paint.linear[2] * coverage, coverage});
    }
  }
  tile->stamp_revision(0, {0, 0, S - 1, S - 1});
  return tile;
}

// Visits every pixel of every tile touching `r`, creating copies on write.
PaintIndexTileMap edit_tiles(const PaintIndexTileMap& base, PixelRect r,
    const std::function<bool(int x, int y, std::uint16_t& slot, std::uint8_t& coverage)>& edit) {
  std::vector<PaintTileKey> keys;
  if (!r.empty())
    for (int y = tile_coord(r.y); y <= tile_coord(r.y + r.height - 1); ++y)
      for (int x = tile_coord(r.x); x <= tile_coord(r.x + r.width - 1); ++x) keys.push_back({x, y});
  std::vector<std::shared_ptr<PaintIndexTile>> results(keys.size());
  parallel_work(keys.size(), keys.size() * kPaintTilePixels, [&](std::size_t t) {
    const auto key = keys[t];
    const auto found = base.find(key);
    const PaintIndexTile* source = found == base.end() ? nullptr : found->second.get();
    std::shared_ptr<PaintIndexTile> tile;
    for (int y = std::max(key.y * S, r.y); y < std::min(key.y * S + S, r.y + r.height); ++y)
      for (int x = std::max(key.x * S, r.x); x < std::min(key.x * S + S, r.x + r.width); ++x) {
        const auto i = std::size_t(y - key.y * S) * S + std::size_t(x - key.x * S);
        std::uint16_t slot = source ? source->slot(i) : 0;
        std::uint8_t coverage = source ? source->coverage(i) : 0;
        if (!edit(x, y, slot, coverage)) continue;
        if (!tile) tile = source ? std::make_shared<PaintIndexTile>(*source) : std::make_shared<PaintIndexTile>();
        tile->set(i, slot, coverage);
      }
    results[t] = std::move(tile);
  });
  auto tiles = base;
  for (std::size_t t = 0; t < keys.size(); ++t) {
    if (!results[t]) continue;
    if (results[t]->empty()) tiles.erase(keys[t]);
    else tiles[keys[t]] = std::move(results[t]);
  }
  if (tiles.size() > kMaximumPaintTiles) throw std::runtime_error("The fill exceeds the Paint Layer tile limit");
  return tiles;
}
}  // namespace

PaintTileMap resolve_indexed_paint(const PaintIndexedColor& indexed, PaintPixelFormat format) {
  const auto paints = entry_paints(indexed);
  ContentHasher hasher;
  for (const auto& paint : paints)
    for (const auto value : paint.linear) hasher << double(value);
  const auto palette = hasher.finish().low;
  auto& cache = resolve_cache();
  PaintTileMap tiles;
  std::vector<std::pair<PaintTileKey, const std::shared_ptr<const PaintIndexTile>*>> missing;
  {
    const std::scoped_lock lock(cache.mutex);
    for (const auto& [key, tile] : indexed.tiles) {
      const auto found = cache.tiles.find({tile.get(), palette, format});
      if (found != cache.tiles.end() && !found->second.first.expired()) tiles.emplace(key, found->second.second);
      else missing.emplace_back(key, &tile);
    }
  }
  std::vector<std::shared_ptr<const PaintTile>> made(missing.size());
  parallel_work(missing.size(), missing.size() * kPaintTilePixels,
                [&](std::size_t i) { made[i] = resolve_tile(**missing[i].second, paints, format); });
  const std::scoped_lock lock(cache.mutex);
  if (cache.tiles.size() > 8192) std::erase_if(cache.tiles, [](const auto& entry) { return entry.second.first.expired(); });
  if (cache.tiles.size() > 8192) cache.tiles.clear();
  for (std::size_t i = 0; i < missing.size(); ++i) {
    const auto& source = *missing[i].second;
    cache.tiles[{source.get(), palette, format}] = {source, made[i]};
    tiles.emplace(missing[i].first, std::move(made[i]));
  }
  return tiles;
}

PaintIndexTileMap fill_index_pixels(const PaintIndexedColor& indexed, const PaintFillRegion& region, std::uint16_t slot,
                                    double coverage, const PixelMask* selection, PaintFillTarget target,
                                    bool behind_lines, std::stop_token stop) {
  const auto written = std::uint8_t(std::lround(std::clamp(coverage, 0.0, 1.0) * 255));
  auto tiles = edit_tiles(indexed.tiles, region.bounds, [&](int x, int y, std::uint16_t& s, std::uint8_t& c) {
    if (!(region.at(x, y) & PaintFillRegion::kCovered)) return false;
    const auto clip = selection ? selection->at(x, y) : std::uint8_t{255};
    if (!clip || (target != PaintFillTarget::any && (c >= 128) != (target == PaintFillTarget::painted))) return false;
    if (behind_lines && s && s != slot && c >= 128) return false;
    // A partial selection blends coverage; the pixel still shows one entry.
    const auto next = std::uint8_t((int(written) * clip + int(c) * (255 - clip)) / 255);
    if (s == slot && c == next) return false;
    s = slot;
    c = next;
    return true;
  });
  if (stop.stop_requested()) throw std::runtime_error("Fill canceled");
  return tiles;
}

PaintIndexTileMap apply_indexed_edit(const PaintIndexedColor& base, const PaintTileMap& base_resolved,
                                     const PaintTileMap& edited) {
  const auto paints = entry_paints(base);
  PaintIndexTileMap tiles = base.tiles;
  for (const auto& [key, tile] : edited) {
    const auto before = base_resolved.find(key);
    if (before != base_resolved.end() && before->second == tile) continue;  // untouched
    const auto found = base.tiles.find(key);
    auto out = found == base.tiles.end() ? std::make_shared<PaintIndexTile>() : std::make_shared<PaintIndexTile>(*found->second);
    for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
      const auto pixel = PaintTile::encode_rgba8(tile->pixel(i), .5F);
      if (!pixel[3]) { out->set(i, 0, 0); continue; }
      std::uint16_t slot = out->slot(i);
      const auto same = [&](std::uint16_t s) {
        if (!s || s > paints.size()) return false;
        const auto& c = paints[s - 1].straight;
        return std::abs(int(c[0]) - pixel[0]) <= 2 && std::abs(int(c[1]) - pixel[1]) <= 2 && std::abs(int(c[2]) - pixel[2]) <= 2;
      };
      if (!same(slot))
        for (std::uint16_t s = 1; s <= paints.size(); ++s)
          if (same(s)) { slot = s; break; }
      if (!slot) continue;
      const float entry_alpha = paints[slot - 1].linear[3];
      out->set(i, slot, std::uint8_t(std::clamp(std::lround(pixel[3] / std::max(entry_alpha, 1e-3F)), 0L, 255L)));
    }
    if (out->empty()) tiles.erase(key);
    else tiles[key] = std::move(out);
  }
  for (const auto& [key, tile] : base.tiles)
    if (!edited.contains(key) && base_resolved.contains(key)) tiles.erase(key);  // erased completely
  return tiles;
}

std::optional<PaintIndexConversion> index_paint_tiles(const PaintTileMap& source, std::stop_token stop) {
  PaintIndexConversion out;
  std::map<std::array<std::uint8_t, 3>, std::uint16_t> slots;
  for (const auto& [key, tile] : source) {
    if (stop.stop_requested()) throw std::runtime_error("Conversion canceled");
    auto index = std::make_shared<PaintIndexTile>();
    for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
      const auto pixel = PaintTile::encode_rgba8(tile->pixel(i), .5F);
      if (!pixel[3]) continue;
      const std::array<std::uint8_t, 3> rgb{pixel[0], pixel[1], pixel[2]};
      auto found = slots.find(rgb);
      if (found == slots.end()) {
        if (out.indexed.entries.size() >= kMaximumPaintColorEntries) return std::nullopt;
        out.indexed.entries.push_back({make_uuid_v7(), Color{pixel[0], pixel[1], pixel[2], 255}});
        found = slots.emplace(rgb, std::uint16_t(out.indexed.entries.size())).first;
      }
      out.soft += pixel[3] < 255;
      index->set(i, found->second, pixel[3]);
    }
    if (!index->empty()) out.indexed.tiles.emplace(key, std::move(index));
  }
  return out;
}

PixelMask paint_index_entry_mask(const PaintIndexedColor& indexed, std::uint16_t slot, std::stop_token stop) {
  std::optional<PixelRect> bounds;
  for (const auto& [key, tile] : indexed.tiles) {
    const PixelRect r{key.x * S, key.y * S, S, S};
    bounds = bounds ? unite_pixel_rects(*bounds, r) : r;
  }
  if (!bounds) return {};
  check_pixel_selection_work(*bounds, stop);
  std::vector<std::uint8_t> coverage(std::size_t(bounds->width) * std::size_t(bounds->height));
  for (const auto& [key, tile] : indexed.tiles)
    for (int y = 0; y < S; ++y)
      for (int x = 0; x < S; ++x) {
        const auto i = std::size_t(y) * S + std::size_t(x);
        if (tile->slot(i) != slot) continue;
        coverage[std::size_t(key.y * S + y - bounds->y) * std::size_t(bounds->width) + std::size_t(key.x * S + x - bounds->x)] =
            tile->coverage(i);
      }
  return {*bounds, std::move(coverage), stop};
}

std::vector<std::size_t> paint_index_use_counts(const PaintIndexedColor& indexed) {
  std::vector<std::size_t> counts(indexed.entries.size());
  for (const auto& [key, tile] : indexed.tiles)
    for (std::size_t i = 0; i < kPaintTilePixels; ++i)
      if (const auto slot = tile->slot(i); slot && slot <= counts.size()) ++counts[slot - 1];
  return counts;
}

}  // namespace vecto::core
