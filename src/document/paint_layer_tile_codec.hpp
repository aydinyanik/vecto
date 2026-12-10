#pragma once

#include "icc_profile_codec.hpp"
#include "vecto/core/paint_layer.hpp"

#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Paint Layer tiles persist as base64 of a pixel-word PackBits stream: header
// h < 128 introduces h + 1 literal pixels, h >= 128 repeats one pixel h - 126 times.
// `size` is the bytes per pixel: 4 (rgba8), 8 (rgba16f), 3 (Indexed Color) or
// 1 (saved selection coverage); `raw` holds whole pixels.
inline std::string pack_pixel_words(const std::vector<std::uint8_t>& raw, std::size_t size) {
  const std::size_t pixels = raw.size() / size;
  const auto same = [&](std::size_t a, std::size_t b) {
    return std::memcmp(raw.data() + a * size, raw.data() + b * size, size) == 0;
  };
  std::vector<std::uint8_t> packed;
  packed.reserve(raw.size() / 4);
  std::size_t i = 0;
  while (i < pixels) {
    std::size_t run = 1;
    while (i + run < pixels && run < 129 && same(i, i + run)) ++run;
    if (run >= 2) {
      packed.push_back(static_cast<std::uint8_t>(run + 126));
      packed.insert(packed.end(), raw.begin() + std::ptrdiff_t(i * size), raw.begin() + std::ptrdiff_t((i + 1) * size));
      i += run;
      continue;
    }
    std::size_t literal = 1;
    while (i + literal < pixels && literal < 128 &&
           !(i + literal + 1 < pixels && same(i + literal, i + literal + 1))) ++literal;
    packed.push_back(static_cast<std::uint8_t>(literal - 1));
    packed.insert(packed.end(), raw.begin() + std::ptrdiff_t(i * size), raw.begin() + std::ptrdiff_t((i + literal) * size));
    i += literal;
  }
  return icc_bytes_base64(packed);
}

// Decodes at most `pixels` pixels; callers check the decoded size.
inline std::optional<std::vector<std::uint8_t>> unpack_pixel_words(std::string_view text, std::size_t size,
                                                                   std::size_t pixels = kPaintTilePixels) {
  const auto packed = icc_bytes_from_base64(text);
  if (!packed) return std::nullopt;
  std::vector<std::uint8_t> raw;
  raw.reserve(pixels * size);
  std::size_t i = 0;
  while (i < packed->size()) {
    const std::uint8_t header = (*packed)[i++];
    const std::size_t count = header < 128 ? header + 1u : header - 126u;
    const std::size_t payload = header < 128 ? count * size : size;
    if (i + payload > packed->size() || raw.size() + count * size > pixels * size) return std::nullopt;
    if (header < 128) raw.insert(raw.end(), packed->begin() + std::ptrdiff_t(i), packed->begin() + std::ptrdiff_t(i + payload));
    else for (std::size_t k = 0; k < count; ++k)
      raw.insert(raw.end(), packed->begin() + std::ptrdiff_t(i), packed->begin() + std::ptrdiff_t(i + size));
    i += payload;
  }
  return raw;
}

inline std::string paint_layer_tile_base64(const PaintTile& tile) {
  return pack_pixel_words(tile.bytes(), tile.bytes().size() / kPaintTilePixels);
}

inline std::optional<PaintTile> paint_layer_tile_from_base64(PaintPixelFormat format, std::string_view text) {
  auto raw = unpack_pixel_words(text, format == PaintPixelFormat::rgba8 ? 4 : 8);
  if (!raw) return std::nullopt;
  return PaintTile::from_bytes(format, std::move(*raw));
}

inline std::string paint_index_tile_base64(const PaintIndexTile& tile) { return pack_pixel_words(tile.bytes(), 3); }

inline std::optional<PaintIndexTile> paint_index_tile_from_base64(std::string_view text) {
  auto raw = unpack_pixel_words(text, 3);
  if (!raw) return std::nullopt;
  return PaintIndexTile::from_bytes(std::move(*raw));
}

}  // namespace vecto::core
