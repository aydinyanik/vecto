#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <stdexcept>

// Tile-parallel pixel-selection edits. Each task owns one output tile, reads
// tile memory directly and stamps only the rectangle it changed, so renderers
// update resident tiles in place.
namespace vecto::core {
namespace {
constexpr int S = kPaintTileSize;
int tile_coord(int p) { return p >= 0 ? p / S : (p + 1) / S - 1; }

struct ChangedRect {
  int x0{S}, y0{S}, x1{-1}, y1{-1};
  void add(int x, int y) noexcept { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); }
  [[nodiscard]] std::array<int, 4> rect() const noexcept { return {x0, y0, x1, y1}; }
};

struct TileResult {
  std::shared_ptr<PaintTile> tile;  // null: unchanged
  bool remove{};
};

void for_each_tile(std::size_t count, std::stop_token stop, const std::function<void(std::size_t)>& task) {
  parallel_work(count, count * kPaintTilePixels,
      [&](std::size_t index) { if (!stop.stop_requested()) task(index); });
}

std::vector<std::pair<PaintTileKey, const PaintTile*>> tiles_touching(const PaintTileMap& tiles, PixelRect r) {
  std::vector<std::pair<PaintTileKey, const PaintTile*>> touched;
  if (r.empty()) return touched;
  for (const auto& [key, tile] : tiles)
    if (key.x * S < r.x + r.width && (key.x + 1) * S > r.x && key.y * S < r.y + r.height && (key.y + 1) * S > r.y)
      touched.emplace_back(key, tile.get());
  return touched;
}

const PaintTile* find_tile(const PaintTileMap& tiles, PaintTileKey key) {
  const auto found = tiles.find(key);
  return found == tiles.end() ? nullptr : found->second.get();
}

// Calls visit(x, y, index) for each tile pixel inside `r`, in tile-local coordinates.
template <class Visit>
void visit_tile_rect(PaintTileKey key, PixelRect r, Visit&& visit) {
  const int ox = key.x * S, oy = key.y * S;
  for (int y = std::max(oy, r.y); y < std::min(oy + S, r.y + r.height); ++y)
    for (int x = std::max(ox, r.x); x < std::min(ox + S, r.x + r.width); ++x)
      visit(x - ox, y - oy, std::size_t(y - oy) * S + std::size_t(x - ox));
}

PixelRect intersection(PixelRect a, PixelRect b) noexcept {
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

PaintTileMap merge_results(PaintTileMap base, const std::vector<PaintTileKey>& keys, std::vector<TileResult>& results,
                           std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Selection canceled");
  for (std::size_t t = 0; t < keys.size(); ++t)
    if (results[t].tile) base[keys[t]] = std::move(results[t].tile);
  if (base.size() > kMaximumPaintTiles) throw std::runtime_error("Pixel edit exceeds the Paint Layer tile limit");
  return base;
}

float kernel(double value, PaintResampling mode) {
  const double x = std::abs(value);
  if (mode == PaintResampling::bilinear) return float(std::max(0.0, 1 - x));
  if (mode == PaintResampling::lanczos) {
    if (x < 1e-8) return 1;
    if (x >= 3) return 0;
    const double p = std::numbers::pi * x;
    return float(std::sin(p) * std::sin(p / 3) / (p * p / 3));
  }
  const double b = mode == PaintResampling::bicubic ? 1.0 / 3 : 0, c = mode == PaintResampling::bicubic ? 1.0 / 3 : .5;
  if (x < 1) return float(((12 - 9*b - 6*c)*x*x*x + (-18 + 12*b + 6*c)*x*x + 6 - 2*b) / 6);
  if (x < 2) return float(((-b - 6*c)*x*x*x + (6*b + 30*c)*x*x + (-12*b - 48*c)*x + 8*b + 24*c) / 6);
  return 0;
}

// Selected pixels inside `r`, weighted by coverage, decoded once into linear
// premultiplied floats so resampling taps need no tile lookups.
struct SelectedPixels {
  PixelRect r;
  std::vector<PaintPixel> pixels;
  [[nodiscard]] const PaintPixel* at(int x, int y) const noexcept {
    if (x < r.x || y < r.y || x >= r.x + r.width || y >= r.y + r.height) return nullptr;
    return &pixels[std::size_t(y - r.y) * std::size_t(r.width) + std::size_t(x - r.x)];
  }
};

SelectedPixels selected_pixels(const PaintLayerIntent& source, const PixelMask& mask, PixelRect r) {
  SelectedPixels out{r, std::vector<PaintPixel>(std::size_t(r.width) * std::size_t(r.height))};
  for (const auto key : keys_touching(r)) {
    const auto* tile = find_tile(source.tiles, key);
    if (!tile) continue;
    visit_tile_rect(key, r, [&](int x, int y, std::size_t i) {
      const int gx = key.x * S + x, gy = key.y * S + y;
      const auto coverage = mask.at(gx, gy);
      if (!coverage || tile->transparent(i)) return;
      auto pixel = tile->pixel(i);
      for (auto& c : pixel) c *= coverage / 255.F;
      out.pixels[std::size_t(gy - r.y) * std::size_t(r.width) + std::size_t(gx - r.x)] = pixel;
    });
  }
  return out;
}
}  // namespace

PaintTileMap erase_selected_pixels(const PaintLayerIntent& layer, const PixelMask& mask, std::stop_token stop) {
  const auto r = mask.bounds();
  const auto touched = tiles_touching(layer.tiles, r);
  std::vector<TileResult> results(touched.size());
  for_each_tile(touched.size(), stop, [&](std::size_t t) {
    const auto [key, tile] = touched[t];
    auto& out = results[t];
    ChangedRect changed;
    visit_tile_rect(key, r, [&](int x, int y, std::size_t i) {
      const auto coverage = mask.at(key.x * S + x, key.y * S + y);
      if (!coverage || tile->transparent(i)) return;
      if (!out.tile) out.tile = std::make_shared<PaintTile>(*tile);
      auto pixel = tile->pixel(i);
      for (auto& c : pixel) c *= 1 - coverage / 255.F;
      out.tile->set_pixel(i, pixel);
      changed.add(x, y);
    });
    if (!out.tile) return;
    out.remove = out.tile->empty();
    out.tile->stamp_revision(tile->revision().id, changed.rect());
  });
  check_pixel_selection_work(r, stop);
  auto tiles = layer.tiles;
  for (std::size_t t = 0; t < touched.size(); ++t) {
    if (results[t].remove) tiles.erase(touched[t].first);
    else if (results[t].tile) tiles[touched[t].first] = std::move(results[t].tile);
  }
  return tiles;
}

PaintTileMap lift_selected_pixels(const PaintLayerIntent& layer, const PixelMask& mask, std::stop_token stop) {
  const auto r = mask.bounds();
  const auto touched = tiles_touching(layer.tiles, r);
  std::vector<TileResult> results(touched.size());
  for_each_tile(touched.size(), stop, [&](std::size_t t) {
    const auto [key, tile] = touched[t];
    auto& out = results[t];
    visit_tile_rect(key, r, [&](int x, int y, std::size_t i) {
      const auto coverage = mask.at(key.x * S + x, key.y * S + y);
      if (!coverage || tile->transparent(i)) return;
      if (!out.tile) out.tile = std::make_shared<PaintTile>(layer.format);
      if (coverage == 255 && layer.format == PaintPixelFormat::rgba8) {
        const auto* p = tile->bytes().data() + i * 4;
        out.tile->set_rgba8(i, {p[0], p[1], p[2], p[3]});
        return;
      }
      auto pixel = tile->pixel(i);
      for (auto& c : pixel) c *= coverage / 255.F;
      out.tile->set_pixel(i, pixel);
    });
    if (out.tile && out.tile->empty()) out.tile.reset();
    if (out.tile) out.tile->stamp_revision(0, {0, 0, S - 1, S - 1});
  });
  check_pixel_selection_work(r, stop);
  PaintTileMap lifted;
  for (std::size_t t = 0; t < touched.size(); ++t)
    if (results[t].tile) lifted.emplace(touched[t].first, std::move(results[t].tile));
  return lifted;
}

PaintTileMap move_selected_pixels(PaintTileMap base, const PaintLayerIntent& source, const PixelMask& mask,
                                  int dx, int dy, std::stop_token stop) {
  if (mask.empty()) return base;
  const auto from = mask.bounds();
  const PixelRect r{from.x + dx, from.y + dy, from.width, from.height};
  check_pixel_selection_work(r, stop);
  const auto keys = keys_touching(r);
  std::vector<TileResult> results(keys.size());
  for_each_tile(keys.size(), stop, [&](std::size_t t) {
    const auto key = keys[t];
    const auto* under = find_tile(base, key);
    auto& out = results[t];
    ChangedRect changed;
    PaintTileKey cached_key{};
    const PaintTile* cached = nullptr;
    bool looked_up = false;
    visit_tile_rect(key, r, [&](int x, int y, std::size_t i) {
      const int sx = key.x * S + x - dx, sy = key.y * S + y - dy;
      const auto coverage = mask.at(sx, sy);
      if (!coverage) return;
      const PaintTileKey source_key{tile_coord(sx), tile_coord(sy)};
      if (!looked_up || source_key != cached_key) { cached_key = source_key; cached = find_tile(source.tiles, source_key); looked_up = true; }
      if (!cached) return;
      const auto from_index = std::size_t(sy - source_key.y * S) * S + std::size_t(sx - source_key.x * S);
      if (cached->transparent(from_index)) return;
      if (!out.tile) out.tile = under ? std::make_shared<PaintTile>(*under) : std::make_shared<PaintTile>(source.format);
      changed.add(x, y);
      if (coverage == 255 && source.format == PaintPixelFormat::rgba8 && cached->bytes()[from_index * 4 + 3] == 255) {
        const auto* p = cached->bytes().data() + from_index * 4;
        out.tile->set_rgba8(i, {p[0], p[1], p[2], p[3]});
        return;
      }
      auto over = cached->pixel(from_index);
      for (auto& c : over) c *= coverage / 255.F;
      auto pixel = out.tile->pixel(i);
      for (std::size_t c = 0; c < 4; ++c) pixel[c] = over[c] + pixel[c] * (1 - over[3]);
      out.tile->set_pixel(i, pixel);
    });
    if (out.tile) out.tile->stamp_revision(under ? under->revision().id : 0, changed.rect());
  });
  return merge_results(std::move(base), keys, results, stop);
}

PaintTileMap composite_selected_pixels(const PaintLayerIntent& source, const PixelMask& mask,
    const AffineTransform& matrix, PaintResampling mode, PaintTileMap base, std::stop_token stop) {
  const auto inv = inverse(matrix);
  if (!inv) throw std::runtime_error("Selection transform cannot have zero scale");
  if (mask.empty()) return base;
  const auto r = transformed_pixel_rect(mask.bounds(), matrix);
  check_pixel_selection_work(r, stop);
  const auto keys = keys_touching(r);
  const int radius = mode == PaintResampling::nearest ? 0 : mode == PaintResampling::bilinear ? 1 : mode == PaintResampling::lanczos ? 3 : 2;
  const int taps = 2 * radius;
  // The source reach of each output tile, found before the parallel pass,
  // which must not throw.
  std::vector<PixelRect> reaches(keys.size());
  for (std::size_t t = 0; t < keys.size(); ++t) {
    const auto destination = intersection(PixelRect{keys[t].x * S, keys[t].y * S, S, S}, r);
    if (destination.empty()) continue;
    const auto reach = transformed_pixel_rect(destination, *inv);
    reaches[t] = intersection({reach.x - radius - 1, reach.y - radius - 1, reach.width + 2 * radius + 2, reach.height + 2 * radius + 2},
                              mask.bounds());
  }
  std::vector<TileResult> results(keys.size());
  for_each_tile(keys.size(), stop, [&](std::size_t t) {
    if (reaches[t].empty()) return;
    const auto key = keys[t];
    const auto buffer = selected_pixels(source, mask, reaches[t]);
    const auto* under = find_tile(base, key);
    auto& out = results[t];
    ChangedRect changed;
    std::array<float, 6> wx{}, wy{};
    visit_tile_rect(key, r, [&](int x, int y, std::size_t i) {
      auto p = transform_point(*inv, {key.x * S + x + .5, key.y * S + y + .5});
      PaintPixel selected{};
      if (!taps) {
        if (const auto* s = buffer.at(int(std::floor(p.x)), int(std::floor(p.y)))) selected = *s;
      } else {
        // The same taps, weights and normalization as a per-pixel resample.
        p.x -= .5; p.y -= .5;
        const int left = int(std::floor(p.x)) - radius + 1, top = int(std::floor(p.y)) - radius + 1;
        for (int k = 0; k < taps; ++k) { wx[std::size_t(k)] = kernel(p.x - (left + k), mode); wy[std::size_t(k)] = kernel(p.y - (top + k), mode); }
        float total = 0;
        for (int j = 0; j < taps; ++j)
          for (int k = 0; k < taps; ++k) {
            const float weight = wx[std::size_t(k)] * wy[std::size_t(j)];
            if (std::abs(weight) < 1e-8F) continue;
            total += weight;
            if (const auto* s = buffer.at(left + k, top + j))
              for (std::size_t c = 0; c < 4; ++c) selected[c] += (*s)[c] * weight;
          }
        if (total > 0) for (auto& c : selected) c = std::max(0.F, c / total);
        selected[3] = std::clamp(selected[3], 0.F, 1.F);
      }
      if (selected[3] <= 0) return;
      if (!out.tile) out.tile = under ? std::make_shared<PaintTile>(*under) : std::make_shared<PaintTile>(source.format);
      auto pixel = out.tile->pixel(i);
      for (std::size_t c = 0; c < 4; ++c) pixel[c] = selected[c] + pixel[c] * (1 - selected[3]);
      out.tile->set_pixel(i, pixel);
      changed.add(x, y);
    });
    if (out.tile) out.tile->stamp_revision(under ? under->revision().id : 0, changed.rect());
  });
  return merge_results(std::move(base), keys, results, stop);
}

PaintTileMap transform_selected_pixels(const PaintLayerIntent& layer, const PixelMask& mask,
    const AffineTransform& matrix, PaintResampling mode, bool duplicate, std::stop_token stop) {
  if (!inverse(matrix)) throw std::runtime_error("Selection transform cannot have zero scale");
  if (mask.empty() || matrix == AffineTransform{}) return layer.tiles;
  return composite_selected_pixels(layer, mask, matrix, mode,
                                   duplicate ? layer.tiles : erase_selected_pixels(layer, mask, stop), stop);
}
PaintTileMap pixel_mask_tiles(const PixelMask& mask, std::stop_token stop) {
  PaintTileMap tiles;
  const auto r = mask.bounds();
  if (mask.empty()) return tiles;
  const auto coverage = mask.coverage();
  for (int ty = tile_coord(r.y); ty <= tile_coord(r.y + r.height - 1); ++ty) {
    check_pixel_selection_work(r, stop);
    for (int tx = tile_coord(r.x); tx <= tile_coord(r.x + r.width - 1); ++tx) {
      std::shared_ptr<PaintTile> tile;
      const int x0 = std::max(r.x, tx * S), x1 = std::min(r.x + r.width, (tx + 1) * S);
      const int y0 = std::max(r.y, ty * S), y1 = std::min(r.y + r.height, (ty + 1) * S);
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
          if (const auto value = coverage[std::size_t(y - r.y) * std::size_t(r.width) + std::size_t(x - r.x)]) {
            if (!tile) tile = std::make_shared<PaintTile>(PaintPixelFormat::rgba8);
            tile->set_rgba8(std::size_t(y - ty * S) * S + std::size_t(x - tx * S), {255, 255, 255, value});
          }
      if (tile) tiles.emplace(PaintTileKey{tx, ty}, std::move(tile));
    }
  }
  return tiles;
}

PixelMask tiles_pixel_mask(const PaintTileMap& tiles, std::stop_token stop) {
  PixelRect r{};
  for (const auto& [key, tile] : tiles) r = unite_pixel_rects(r, {key.x * S, key.y * S, S, S});
  if (r.empty()) return {};
  check_pixel_selection_work(r, stop);
  std::vector<std::uint8_t> coverage(std::size_t(r.width) * std::size_t(r.height));
  for (const auto& [key, tile] : tiles) {
    check_pixel_selection_work(r, stop);
    if (!tile) continue;
    for (int y = 0; y < S; ++y)
      for (int x = 0; x < S; ++x) {
        const auto i = std::size_t(y) * S + std::size_t(x);
        const auto v = paint_tile_rgba8(*tile, i);
        const int luminance = (2126 * v[0] + 7152 * v[1] + 722 * v[2] + 5000) / 10000;
        coverage[std::size_t(key.y * S + y - r.y) * std::size_t(r.width) + std::size_t(key.x * S + x - r.x)] =
            std::uint8_t((luminance * v[3] + 127) / 255);
      }
  }
  return {r, std::move(coverage), stop};
}
}  // namespace vecto::core
