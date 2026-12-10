#include "vecto/core/paint_layer.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace vecto::core {
namespace {

std::size_t bytes_per_pixel(PaintPixelFormat format) noexcept {
  return format == PaintPixelFormat::rgba8 ? 4 : 8;
}

const std::array<float, 256>& srgb_decode_table() noexcept {
  static const auto table = [] {
    std::array<float, 256> result{};
    for (int i = 0; i < 256; ++i) {
      const double c = i / 255.0;
      result[i] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
    }
    return result;
  }();
  return table;
}

// Encoded sRGB in 0..255 units at 4096 linear steps; lookups interpolate, so
// quantization keeps the fraction that dithering needs.
const std::array<float, 4097>& srgb_encode_table() noexcept {
  static const auto table = [] {
    std::array<float, 4097> result{};
    for (int i = 0; i <= 4096; ++i) {
      const double c = i / 4096.0;
      const double encoded = c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
      result[i] = static_cast<float>(encoded * 255.0);
    }
    return result;
  }();
  return table;
}

std::uint8_t quantize(float value, float threshold) noexcept {
  return static_cast<std::uint8_t>(std::clamp(value + threshold, 0.F, 255.F));
}

std::uint8_t encode_srgb(float linear, float threshold) noexcept {
  const float position = std::clamp(linear, 0.F, 1.F) * 4096.F;
  const auto index = static_cast<std::size_t>(position);
  const auto& table = srgb_encode_table();
  const float encoded = index >= 4096 ? table[4096]
      : table[index] + (table[index + 1] - table[index]) * (position - float(index));
  return quantize(encoded, threshold);
}

// 16x16 Bayer thresholds in [0, 1), indexed by tile-local pixel position.
const std::array<float, 256>& bayer_thresholds() noexcept {
  static const auto table = [] {
    std::array<float, 256> result{};
    for (int y = 0; y < 16; ++y)
      for (int x = 0; x < 16; ++x) {
        int value = 0;
        for (int bit = 0; bit < 4; ++bit) {
          const int xb = (x >> bit) & 1, yb = (y >> bit) & 1;
          value |= ((xb ^ yb) << (2 * (3 - bit) + 1)) | (yb << (2 * (3 - bit)));
        }
        result[std::size_t(y * 16 + x)] = (float(value) + .5F) / 256.F;
      }
    return result;
  }();
  return table;
}

}  // namespace

PaintTile::PaintTile(PaintPixelFormat format)
    : format_(format), bytes_(kPaintTilePixels * bytes_per_pixel(format), 0) {}

PaintPixel PaintTile::pixel(std::size_t index) const noexcept {
  if (format_ == PaintPixelFormat::rgba8) {
    const auto* p = bytes_.data() + index * 4;
    const float alpha = p[3] / 255.F;
    if (alpha <= 0.F) return {};
    const auto& decode = srgb_decode_table();
    return {decode[p[0]] * alpha, decode[p[1]] * alpha, decode[p[2]] * alpha, alpha};
  }
  PaintPixel result{};
  for (std::size_t c = 0; c < 4; ++c) {
    std::uint16_t half{};
    std::memcpy(&half, bytes_.data() + index * 8 + c * 2, 2);
    result[c] = paint_half_to_float(half);
  }
  return result;
}

void PaintTile::set_pixel(std::size_t index, const PaintPixel& value) noexcept {
  const float alpha = std::clamp(value[3], 0.F, 1.F);
  if (format_ == PaintPixelFormat::rgba8) {
    const auto encoded = encode_rgba8(value, paint_dither(index));
    std::copy(encoded.begin(), encoded.end(), bytes_.begin() + std::ptrdiff_t(index * 4));
    return;
  }
  for (std::size_t c = 0; c < 4; ++c) {
    const std::uint16_t half = paint_float_to_half(c == 3 ? alpha : std::clamp(value[c], 0.F, alpha));
    std::memcpy(bytes_.data() + index * 8 + c * 2, &half, 2);
  }
}

float paint_dither(std::size_t index) noexcept {
  const std::size_t x = index % kPaintTileSize, y = index / kPaintTileSize;
  return bayer_thresholds()[(y % 16) * 16 + x % 16];
}

std::array<std::uint8_t, 4> PaintTile::encode_rgba8(const PaintPixel& value, float threshold) noexcept {
  const float alpha = std::clamp(value[3], 0.F, 1.F);
  const auto a8 = quantize(alpha * 255.F, threshold);
  if (a8 == 0) return {};
  // Color is unpremultiplied by the exact alpha, so dithering alpha never tints it.
  const float unpremultiply = 1.F / alpha;
  return {encode_srgb(value[0] * unpremultiply, threshold), encode_srgb(value[1] * unpremultiply, threshold),
          encode_srgb(value[2] * unpremultiply, threshold), a8};
}

void PaintTile::stamp_revision(std::uint64_t predecessor, const std::array<int, 4>& changed,
                               std::shared_ptr<const PaintTileGpuPixels> gpu) noexcept {
  static std::atomic<std::uint64_t> next{1};
  revision_ = {next.fetch_add(1, std::memory_order_relaxed), predecessor, changed, std::move(gpu)};
}

bool PaintTile::empty() const noexcept {
  const std::size_t stride = bytes_per_pixel(format_), offset = format_ == PaintPixelFormat::rgba8 ? 3 : 6;
  for (std::size_t i = offset; i < bytes_.size(); i += stride)
    if (bytes_[i] != 0 || (stride == 8 && bytes_[i + 1] != 0)) return false;
  return true;
}

std::optional<PaintTile> PaintTile::from_bytes(PaintPixelFormat format, std::vector<std::uint8_t> bytes) {
  if (format != PaintPixelFormat::rgba8 && format != PaintPixelFormat::rgba16f) return std::nullopt;
  if (bytes.size() != kPaintTilePixels * bytes_per_pixel(format)) return std::nullopt;
  PaintTile tile(format);
  tile.bytes_ = std::move(bytes);
  if (format == PaintPixelFormat::rgba16f) {
    // Reject nonfinite or non-premultiplied half data instead of rendering it.
    for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
      const auto p = tile.pixel(i);
      if (!std::ranges::all_of(p, [](float v) { return std::isfinite(v) && v >= 0.F; }) ||
          p[3] > 1.F || p[0] > p[3] || p[1] > p[3] || p[2] > p[3]) return std::nullopt;
    }
  }
  return tile;
}

bool same_paint_tiles(const PaintTileMap& a, const PaintTileMap& b) noexcept {
  return a.size() == b.size() && std::ranges::equal(a, b, [](const auto& left, const auto& right) {
    return left.first == right.first && left.second && right.second &&
        (left.second == right.second || *left.second == *right.second);
  });
}

bool valid_paint_layer(const PaintLayerIntent& layer) noexcept {
  if (!std::isfinite(layer.density) || layer.density < kMinimumPaintDensity ||
      layer.density > kMaximumPaintDensity || layer.tiles.size() > kMaximumPaintTiles ||
      (layer.format != PaintPixelFormat::rgba8 && layer.format != PaintPixelFormat::rgba16f))
    return false;
  const auto in_range = [](PaintTileKey key) {
    return key.x > -kPaintTileCoordinateLimit && key.x < kPaintTileCoordinateLimit &&
        key.y > -kPaintTileCoordinateLimit && key.y < kPaintTileCoordinateLimit;
  };
  if (layer.indexed) {
    const auto& indexed = *layer.indexed;
    if (!layer.tiles.empty() || layer.floating || indexed.entries.size() > kMaximumPaintColorEntries ||
        indexed.tiles.size() > kMaximumPaintTiles)
      return false;
    for (std::size_t i = 0; i < indexed.entries.size(); ++i)
      if (!is_uuid_v7(indexed.entries[i].id.text()) ||
          std::ranges::count(indexed.entries, indexed.entries[i].id, &PaintColorEntry::id) != 1)
        return false;
    return std::ranges::all_of(indexed.tiles, [&](const auto& entry) {
      if (!entry.second || !in_range(entry.first)) return false;
      for (std::size_t i = 0; i < kPaintTilePixels; ++i)
        if (entry.second->slot(i) > indexed.entries.size()) return false;
      return true;
    });
  }
  return std::ranges::all_of(layer.tiles, [&](const auto& entry) {
    return entry.second && entry.second->format() == layer.format && in_range(entry.first);
  });
}

bool PaintIndexTile::empty() const noexcept {
  for (std::size_t i = 0; i < kPaintTilePixels; ++i)
    if (bytes_[i * 3 + 2]) return false;
  return true;
}

std::optional<PaintIndexTile> PaintIndexTile::from_bytes(std::vector<std::uint8_t> bytes) {
  if (bytes.size() != kPaintTilePixels * 3) return std::nullopt;
  PaintIndexTile tile;
  tile.bytes_ = std::move(bytes);
  return tile;
}

}  // namespace vecto::core
