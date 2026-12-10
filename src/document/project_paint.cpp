#include "project_paint.hpp"
#include "project_storage.hpp"
#include "vecto/core/image_limits.hpp"
#include <zstd.h>
#include <bit>
#include <sstream>

namespace vecto::core::project_storage {
namespace {
void tile(std::ostream& out, PaintTileKey key, const std::vector<std::uint8_t>& raw) {
  number(out, std::bit_cast<std::uint32_t>(key.x), 4); number(out, std::bit_cast<std::uint32_t>(key.y), 4);
  std::string packed(ZSTD_compressBound(raw.size()), '\0');
  const auto size = ZSTD_compress(packed.data(), packed.size(), raw.data(), raw.size(), 3);
  require(!ZSTD_isError(size), "Cannot compress paint tile");
  number(out, size, 4); out.write(packed.data(), static_cast<std::streamsize>(size));
}
PaintTileKey key(std::istream& in) {
  PaintTileKey result{std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(number(in, 4))),
                      std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(number(in, 4)))};
  require(result.x > -kPaintTileCoordinateLimit && result.x < kPaintTileCoordinateLimit &&
          result.y > -kPaintTileCoordinateLimit && result.y < kPaintTileCoordinateLimit);
  return result;
}
std::vector<std::uint8_t> pixels(std::istream& in, std::size_t size) {
  const auto length = number(in, 4); require(length <= ZSTD_compressBound(size));
  const auto packed = read_bytes(in, length);
  std::vector<std::uint8_t> raw(size);
  require(ZSTD_decompress(raw.data(), size, packed.data(), packed.size()) == size, "Corrupt paint tile");
  return raw;
}
}
std::string encode_paint(const PaintLayerIntent& layer) {
  require(valid_paint_layer(layer));
  std::ostringstream out(std::ios::binary);
  out << "VECTO-PAINT-1\n";
  number(out, layer.format == PaintPixelFormat::rgba16f ? 1 : 0, 1);
  number(out, layer.tiles.size(), 4);
  for (const auto& [k, value] : layer.tiles) tile(out, k, value->bytes());
  number(out, layer.indexed ? layer.indexed->tiles.size() : 0, 4);
  if (layer.indexed) for (const auto& [k, value] : layer.indexed->tiles) tile(out, k, value->bytes());
  return out.str();
}
std::uint64_t decoded_paint_bytes(std::string_view bytes, PaintPixelFormat format) {
  constexpr std::string_view magic = "VECTO-PAINT-1\n";
  require(bytes.starts_with(magic), "Corrupt paint layer");
  std::size_t at = magic.size();
  const auto skip = [&](std::uint64_t size) {
    require(size <= bytes.size() - at, "Corrupt paint layer");
    at += static_cast<std::size_t>(size);
  };
  const auto read = [&](unsigned size) {
    const auto start = at;
    skip(size);
    std::uint64_t value{};
    for (unsigned i = 0; i < size; ++i) value |= std::uint64_t(static_cast<unsigned char>(bytes[start + i])) << (8 * i);
    return value;
  };
  const auto tiles = [&] {
    const auto count = read(4);
    require(count <= kMaximumPaintTiles, "Corrupt paint layer");
    for (std::uint64_t i = 0; i < count; ++i) {
      skip(8);  // key
      skip(read(4));
    }
    return count;
  };
  skip(1);  // format, checked by decode_paint
  const auto color = tiles();
  const auto indexed = tiles();
  return color * kPaintTilePixels * (format == PaintPixelFormat::rgba16f ? 8 : 4) + indexed * kPaintTilePixels * 3;
}
std::uint64_t decoded_paint_bytes(const PaintLayerIntent& layer) noexcept {
  const std::uint64_t color = layer.tiles.size();
  const std::uint64_t indexed = layer.indexed ? layer.indexed->tiles.size() : 0U;
  return color * kPaintTilePixels * (layer.format == PaintPixelFormat::rgba16f ? 8 : 4) +
      indexed * kPaintTilePixels * 3;
}
namespace {
thread_local std::uint64_t held_decoded_paint{};
}
bool decoded_paint_fits(std::uint64_t bytes) {
  // Nothing to allocate always fits, even beside an already over-budget document.
  if (bytes == 0U) return true;
  const std::uint64_t budget = image_limits::decoded_budget();
  return held_decoded_paint <= budget && bytes <= budget - held_decoded_paint;
}
HeldDecodedPaint::HeldDecodedPaint(std::uint64_t bytes) noexcept : bytes_(bytes) {
  held_decoded_paint += bytes_;
}
HeldDecodedPaint::~HeldDecodedPaint() {
  held_decoded_paint -= bytes_;
}
void decode_paint(std::string_view bytes, PaintLayerIntent& layer) {
  std::istringstream in(std::string{bytes}, std::ios::binary);
  require(read_bytes(in, 14) == "VECTO-PAINT-1\n");
  require(number(in, 1) == (layer.format == PaintPixelFormat::rgba16f ? 1U : 0U));
  auto count = number(in, 4); require(count <= kMaximumPaintTiles);
  layer.tiles.clear();
  for (std::uint64_t i = 0; i < count; ++i) {
    const auto k = key(in);
    auto value = PaintTile::from_bytes(layer.format, pixels(in, kPaintTilePixels * (layer.format == PaintPixelFormat::rgba16f ? 8 : 4)));
    require(value.has_value());
    require(layer.tiles.emplace(k, std::make_shared<const PaintTile>(std::move(*value))).second);
  }
  count = number(in, 4); require(count <= kMaximumPaintTiles && (layer.indexed || !count));
  if (layer.indexed) layer.indexed->tiles.clear();
  for (std::uint64_t i = 0; i < count; ++i) {
    const auto k = key(in); auto value = PaintIndexTile::from_bytes(pixels(in, kPaintTilePixels * 3));
    require(value.has_value());
    require(layer.indexed->tiles.emplace(k, std::make_shared<const PaintIndexTile>(std::move(*value))).second);
  }
  require(in.peek() == std::char_traits<char>::eof() && valid_paint_layer(layer));
}
}
