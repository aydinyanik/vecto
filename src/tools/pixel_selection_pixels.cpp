// Color Select (docs/features/painting-and-animation.md): perceptual (OKLab)
// distances from sampled colors or a Color Range, with a soft Falloff band.
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace vecto::core {
namespace {
int tile_coord(int p) { return p >= 0 ? p / kPaintTileSize : (p + 1) / kPaintTileSize - 1; }

std::size_t tile_index(int x, int y) {
  return std::size_t(y - tile_coord(y) * kPaintTileSize) * kPaintTileSize + std::size_t(x - tile_coord(x) * kPaintTileSize);
}

constexpr std::uint16_t kHalfOne = 0x3C00;

// sRGB byte of every half-float channel value of an opaque pixel.
const std::vector<std::uint8_t>& opaque_half_table() {
  static const auto table = [] {
    std::vector<std::uint8_t> bytes(65536);
    for (std::size_t h = 0; h < bytes.size(); ++h) {
      const float value = paint_half_to_float(std::uint16_t(h));
      bytes[h] = std::isfinite(value) ? PaintTile::encode_rgba8({value, 0, 0, 1}, .5F)[0] : 0;
    }
    return bytes;
  }();
  return table;
}

// Straight sRGB bytes of a layer pixel; transparent where no tile is stored.
// Neighboring reads share one tile lookup.
struct TileReader final {
  const PaintTileMap& tiles;
  PaintTileKey key{};
  const PaintTile* tile{};
  bool valid{};
  std::array<std::uint8_t, 4> operator()(int x, int y) {
    const PaintTileKey wanted{tile_coord(x), tile_coord(y)};
    if (!valid || wanted != key) {
      const auto found = tiles.find(wanted);
      key = wanted;
      tile = found == tiles.end() ? nullptr : found->second.get();
      valid = true;
    }
    if (!tile) return {};
    return paint_tile_rgba8(*tile, tile_index(x, y));
  }
};

float linear_channel(std::uint8_t byte) {
  static const auto table = [] {
    std::array<float, 256> values{};
    for (std::size_t i = 0; i < values.size(); ++i) {
      const double c = double(i) / 255;
      values[i] = float(c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4));
    }
    return values;
  }();
  return table[byte];
}

// OKLab (L 0..1) of sRGB bytes.
std::array<float, 3> oklab(std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
  const float r = linear_channel(red), g = linear_channel(green), b = linear_channel(blue);
  const float l = std::cbrt(.4122214708F * r + .5363325363F * g + .0514459929F * b);
  const float m = std::cbrt(.2119034982F * r + .6806995451F * g + .1073969566F * b);
  const float s = std::cbrt(.0883024619F * r + .2817188376F * g + .6299787005F * b);
  return {.2104542553F * l + .7936177850F * m - .0040720468F * s,
          1.9779984951F * l - 2.4285922050F * m + .4505937099F * s,
          .0259040371F * l + .7827717662F * m - .8086757660F * s};
}

// Over black, so transparent pixels compare by alpha and ignore hidden color.
std::array<float, 4> weighted_oklab(const std::array<std::uint8_t, 4>& p) {
  const auto weigh = [&](std::uint8_t c) { return std::uint8_t((c * p[3] + 127) / 255); };
  const auto lab = oklab(weigh(p[0]), weigh(p[1]), weigh(p[2]));
  return {lab[0], lab[1], lab[2], p[3] / 255.F};
}

// How far a straight color lies outside a tonal range or skin tones.
double range_distance(PixelColorRange range, const std::array<std::uint8_t, 4>& p) {
  const auto lab = oklab(p[0], p[1], p[2]);
  const double lightness = lab[0];
  double distance = 0;
  switch (range) {
    case PixelColorRange::sampled: break;
    case PixelColorRange::highlights: distance = std::max(0.0, .75 - lightness); break;
    case PixelColorRange::shadows: distance = std::max(0.0, lightness - .35); break;
    case PixelColorRange::midtones: distance = std::max(0.0, std::abs(lightness - .55) - .12); break;
    case PixelColorRange::skin: {
      // Skin of every depth, pale to very deep, lies at hue 41-75 degrees in
      // OKLab with chroma about 0.03-0.12. Hue counts 1.0 per 60 degrees outside
      // that wedge; neutrals (low chroma) and saturated oranges fall away by chroma.
      const double chroma = std::hypot(lab[1], lab[2]);
      const double hue = std::atan2(double(lab[2]), double(lab[1])) * 180 / std::numbers::pi;
      const double off_hue = std::max({0.0, 41 - hue, hue - 75}) / 60;
      const double off_chroma = std::max({0.0, (.03 - chroma) * 6, (chroma - .12) * 4});
      const double off_lightness = std::max({0.0, (.25 - lightness) * 2, (lightness - .95) * 2});
      distance = std::max({off_hue, off_chroma, off_lightness});
      break;
    }
  }
  // Transparent pixels are never in a range.
  return std::max(distance, 1 - p[3] / 255.0);
}

constexpr std::uint8_t kUncomputed = 255;
}  // namespace

std::array<std::uint8_t, 4> paint_tile_rgba8(const PaintTile& tile, std::size_t index) {
  if (tile.format() != PaintPixelFormat::rgba8) {
    std::array<std::uint16_t, 4> half{};
    std::memcpy(half.data(), tile.bytes().data() + index * 8, 8);
    if (half[3] != kHalfOne) return PaintTile::encode_rgba8(tile.pixel(index), .5F);
    const auto& table = opaque_half_table();
    return {table[half[0]], table[half[1]], table[half[2]], 255};
  }
  std::array<std::uint8_t, 4> value{};
  std::copy_n(tile.bytes().data() + index * 4, 4, value.begin());
  return value;
}

PixelColorDistances::PixelColorDistances(PaintTileMap tiles, PixelRect domain, std::span<const Point> samples,
                                         PixelColorRange range)
    : tiles_(std::move(tiles)), domain_(domain), range_(range) {
  check_pixel_selection_work(domain);
  cache_.assign(std::size_t(std::max(0, domain.width)) * std::size_t(std::max(0, domain.height)), kUncomputed);
  if (range != PixelColorRange::sampled) return;
  // Multi-sample: each distinct color under the samples, up to 64.
  for (const auto& sample : samples) {
    const int x = int(std::floor(sample.x)), y = int(std::floor(sample.y));
    if (!domain.contains(x, y) || colors_.size() >= 64) continue;
    const auto color = weighted_oklab(TileReader{tiles_}(x, y));
    if (std::ranges::find(colors_, color) == colors_.end()) colors_.push_back(color);
  }
}

std::uint8_t PixelColorDistances::compute(int x, int y) {
  TileReader reader{tiles_, reader_key_, reader_tile_, reader_valid_};
  const auto pixel = reader(x, y);
  reader_key_ = reader.key;
  reader_tile_ = reader.tile;
  reader_valid_ = reader.valid;
  // The distance depends only on the color: neighboring pixels repeat colors,
  // so a direct-mapped cache skips most OKLab conversions.
  const std::uint32_t key = std::uint32_t(pixel[0]) | std::uint32_t(pixel[1]) << 8 | std::uint32_t(pixel[2]) << 16 |
                            std::uint32_t(pixel[3]) << 24;
  if (color_cache_.empty()) color_cache_.assign(kColorCacheSize, kNoColor);
  auto& slot = color_cache_[(key * 2654435761U) >> (32 - kColorCacheBits)];
  if (std::uint32_t(slot) == key && (slot >> 32) != kNoDistance) return std::uint8_t(slot >> 32);
  const auto value = distance_of(pixel);
  slot = std::uint64_t(key) | std::uint64_t(value) << 32;
  return value;
}

std::uint8_t PixelColorDistances::distance_of(const std::array<std::uint8_t, 4>& pixel) const {
  double distance = 1;
  if (range_ != PixelColorRange::sampled) distance = range_distance(range_, pixel);
  else {
    const auto lab = weighted_oklab(pixel);
    for (const auto& color : colors_) {
      const double delta = std::hypot(double(lab[0] - color[0]), double(lab[1] - color[1]), double(lab[2] - color[2]));
      distance = std::min(distance, std::max(delta, double(std::abs(lab[3] - color[3]))));
    }
  }
  return std::uint8_t(std::lround(std::clamp(distance, 0.0, 1.0) * 254));
}

std::uint8_t PixelColorDistances::at(int x, int y) {
  auto& value = cache_[std::size_t(y - domain_.y) * std::size_t(domain_.width) + std::size_t(x - domain_.x)];
  if (value == kUncomputed) value = compute(x, y);
  return value;
}

void PixelColorDistances::compute_all(std::stop_token stop) {
  if (complete_ || domain_.empty()) return;
  constexpr int kRows = 32;
  constexpr int kBits = 12;  // a small color cache per band of rows
  const auto bands = std::size_t((domain_.height + kRows - 1) / kRows);
  parallel_work(bands, cache_.size(), [&](std::size_t band) {
    if (stop.stop_requested()) return;
    TileReader reader{tiles_};
    std::vector<std::uint64_t> colors(std::size_t(1) << kBits, kNoColor);
    const int top = domain_.y + int(band) * kRows;
    for (int y = top; y < std::min(top + kRows, domain_.y + domain_.height); ++y) {
      auto* row = cache_.data() + std::size_t(y - domain_.y) * std::size_t(domain_.width);
      for (int x = domain_.x; x < domain_.x + domain_.width; ++x) {
        auto& value = row[x - domain_.x];
        if (value != kUncomputed) continue;
        const auto pixel = reader(x, y);
        const std::uint32_t key = std::uint32_t(pixel[0]) | std::uint32_t(pixel[1]) << 8 |
                                  std::uint32_t(pixel[2]) << 16 | std::uint32_t(pixel[3]) << 24;
        auto& slot = colors[(key * 2654435761U) >> (32 - kBits)];
        if (std::uint32_t(slot) == key && (slot >> 32) != kNoDistance) {
          value = std::uint8_t(slot >> 32);
          continue;
        }
        value = distance_of(pixel);
        slot = std::uint64_t(key) | std::uint64_t(value) << 32;
      }
    }
  });
  check_pixel_selection_work(domain_, stop);
  complete_ = true;
}

PixelMask color_pixel_selection(PixelColorDistances& distances, std::span<const Point> seeds, const PixelColorMatch& match,
                                std::stop_token stop) {
  const auto r = distances.domain();
  check_pixel_selection_work(r, stop);
  const auto count = std::size_t(r.width) * std::size_t(r.height);
  const bool sampled = distances.range() == PixelColorRange::sampled;
  if (count == 0 || (sampled && (seeds.empty() || distances.sample_count() == 0))) return {};
  // Every distance up front, in parallel: a flood or a retune then only reads them.
  distances.compute_all(stop);
  // Coverage per quantized distance: full within the tolerance, then a linear fade.
  std::array<std::uint8_t, 255> coverage{};
  const double tolerance = std::clamp(match.tolerance, 0.0, 1.0), falloff = std::clamp(match.falloff, 0.0, 1.0);
  for (std::size_t q = 0; q < coverage.size(); ++q) {
    const double distance = double(q) / 254;
    const double value = distance <= tolerance + 1e-9 ? 1.0 : falloff > 0 ? 1 - (distance - tolerance) / falloff : 0.0;
    coverage[q] = std::uint8_t(std::lround(std::clamp(value, 0.0, 1.0) * 255));
  }
  std::vector<std::uint8_t> selected(count);
  const auto index = [&](int x, int y) { return std::size_t(y - r.y) * std::size_t(r.width) + std::size_t(x - r.x); };
  if (!sampled || !match.contiguous) {
    for (int y = r.y; y < r.y + r.height; ++y) {
      check_pixel_selection_work(r, stop);
      for (int x = r.x; x < r.x + r.width; ++x) selected[index(x, y)] = coverage[distances.at(x, y)];
    }
    return {r, std::move(selected), stop};
  }
  // Each seed floods the pixels connected to it whose coverage is not zero.
  // Rejected pixels are remembered, so painting inside a region stays cheap.
  std::vector<std::uint8_t> rejected(count);
  std::vector<std::uint32_t> queue;
  const auto matches = [&](int x, int y) {
    if (!r.contains(x, y)) return false;
    const auto i = index(x, y);
    if (selected[i] || rejected[i]) return false;
    if (coverage[distances.at(x, y)]) return true;
    rejected[i] = 1;
    return false;
  };
  // Scanline flood: one queue entry per run start keeps memory small on large regions.
  for (const auto seed : seeds) {
    check_pixel_selection_work(r, stop);
    queue.assign(1, 0);
    const int sx = int(std::floor(seed.x)), sy = int(std::floor(seed.y));
    if (!matches(sx, sy)) continue;
    queue.front() = std::uint32_t(index(sx, sy));
    for (std::size_t head = 0; head < queue.size(); ++head) {
      if ((head & 1023) == 0) check_pixel_selection_work(r, stop);
      const auto i = queue[head];
      int x = r.x + int(i % std::uint32_t(r.width));
      const int y = r.y + int(i / std::uint32_t(r.width));
      if (!matches(x, y)) continue;
      while (matches(x - 1, y)) --x;
      bool above = false, below = false;
      for (; matches(x, y); ++x) {
        selected[index(x, y)] = coverage[distances.at(x, y)];
        const bool next_above = matches(x, y - 1), next_below = matches(x, y + 1);
        if (next_above && !above) queue.push_back(std::uint32_t(index(x, y - 1)));
        if (next_below && !below) queue.push_back(std::uint32_t(index(x, y + 1)));
        above = next_above;
        below = next_below;
      }
    }
  }
  return {r, std::move(selected), stop};
}

PaintTileMap backdrop_paint_tiles(const PaintBackdrop& backdrop, PixelRect domain, std::stop_token stop) {
  check_pixel_selection_work(domain, stop);
  PaintTileMap tiles;
  if (domain.empty()) return tiles;
  for (int ty = tile_coord(domain.y); ty <= tile_coord(domain.y + domain.height - 1); ++ty)
    for (int tx = tile_coord(domain.x); tx <= tile_coord(domain.x + domain.width - 1); ++tx) {
      check_pixel_selection_work(domain, stop);
      const auto pixels = backdrop.tile({tx, ty});
      if (!pixels) continue;
      auto tile = std::make_shared<PaintTile>(PaintPixelFormat::rgba8);
      bool visible = false;
      for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
        const PaintPixel value{(*pixels)[i * 4] / 65535.F, (*pixels)[i * 4 + 1] / 65535.F,
                               (*pixels)[i * 4 + 2] / 65535.F, (*pixels)[i * 4 + 3] / 65535.F};
        const auto bytes = PaintTile::encode_rgba8(value, .5F);
        visible |= bytes[3] != 0;
        tile->set_rgba8(i, bytes);
      }
      if (visible) tiles[{tx, ty}] = std::move(tile);
    }
  return tiles;
}

} // namespace vecto::core
