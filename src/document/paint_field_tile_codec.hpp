#pragma once

#include "serialization_json_value.hpp"
#include "vecto/core/paint_field.hpp"

#include <cmath>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace vecto::core {

// Paint Field tiles persist as base64 of little-endian 16-bit values.
inline std::string paint_field_tile_base64(const PaintFieldTile& tile) {
  static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string bytes;
  bytes.reserve(tile.size() * 2);
  for (const auto value : tile) { bytes.push_back(char(value & 0xff)); bytes.push_back(char(value >> 8)); }
  std::string result;
  result.reserve((bytes.size() + 2) / 3 * 4);
  for (std::size_t i = 0; i < bytes.size(); i += 3) {
    const std::uint32_t chunk = (std::uint32_t(std::uint8_t(bytes[i])) << 16) |
        (i + 1 < bytes.size() ? std::uint32_t(std::uint8_t(bytes[i + 1])) << 8 : 0u) |
        (i + 2 < bytes.size() ? std::uint32_t(std::uint8_t(bytes[i + 2])) : 0u);
    result.push_back(alphabet[(chunk >> 18) & 63]);
    result.push_back(alphabet[(chunk >> 12) & 63]);
    result.push_back(i + 1 < bytes.size() ? alphabet[(chunk >> 6) & 63] : '=');
    result.push_back(i + 2 < bytes.size() ? alphabet[chunk & 63] : '=');
  }
  return result;
}

inline std::optional<PaintFieldTile> paint_field_tile_from_base64(std::string_view text) {
  const auto decode = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' ? 62 : c == '/' ? 63 : -1;
  };
  if (text.size() % 4) return std::nullopt;
  std::string bytes;
  for (std::size_t i = 0; i < text.size(); i += 4) {
    std::uint32_t chunk{};
    int padding{};
    for (std::size_t j = 0; j < 4; ++j) {
      if (text[i + j] == '=') { ++padding; chunk <<= 6; continue; }
      const int value = decode(text[i + j]);
      if (value < 0 || padding) return std::nullopt;
      chunk = (chunk << 6) | std::uint32_t(value);
    }
    bytes.push_back(char((chunk >> 16) & 0xff));
    if (padding < 2) bytes.push_back(char((chunk >> 8) & 0xff));
    if (padding < 1) bytes.push_back(char(chunk & 0xff));
  }
  PaintFieldTile tile{};
  if (bytes.size() != tile.size() * 2) return std::nullopt;
  for (std::size_t i = 0; i < tile.size(); ++i)
    tile[i] = std::uint16_t(std::uint8_t(bytes[2 * i]) | (std::uint16_t(std::uint8_t(bytes[2 * i + 1])) << 8));
  return tile;
}

// A grid as a JSON array of {"level","x","y"} tiles with "values" or "uniform".
inline void write_paint_field_tiles(std::ostream& stream, const PaintFieldGrid& grid, std::string_view indent) {
  stream << '[';
  bool first = true;
  for (const auto& [key, node] : grid.sorted()) {
    stream << (first ? "" : ",") << '\n' << indent << "{\"level\":" << key.level << ",\"x\":" << key.x << ",\"y\":" << key.y;
    if (node->samples) stream << ",\"values\":\"" << paint_field_tile_base64(*node->samples) << "\"}";
    else stream << ",\"uniform\":" << node->uniform << '}';
    first = false;
  }
  stream << ']';
}

// Reads write_paint_field_tiles output into an empty grid; the error, if any.
inline std::optional<std::string> read_paint_field_tiles(const Json& tiles, PaintFieldGrid& grid) {
  if (tiles.kind != Json::Kind::array || tiles.array.size() > kMaxPaintFieldTiles) return "invalid Paint Field tiles";
  const auto integral = [](const Json* v) {
    return v && v->kind == Json::Kind::number && std::isfinite(v->number) && std::floor(v->number) == v->number &&
        std::abs(v->number) < 2.0e9;
  };
  for (const auto& encoded : tiles.array) {
    const auto *level = encoded.member("level"), *x = encoded.member("x"), *y = encoded.member("y");
    if (!integral(level) || !integral(x) || !integral(y) || level->number < kPaintFieldMinLevel ||
        level->number > kPaintFieldMaxLevel) return "invalid Paint Field tile";
    const PaintFieldTileKey key{int(level->number), int(x->number), int(y->number)};
    if (grid.find(key)) return "duplicate Paint Field tile";
    if (const auto* uniform = encoded.member("uniform")) {
      if (!integral(uniform) || uniform->number < 0 || uniform->number > 65535) return "invalid Paint Field tile value";
      (void)grid.set_uniform(key, static_cast<std::uint16_t>(uniform->number));
      continue;
    }
    const auto* values = encoded.member("values");
    const auto tile = values && values->kind == Json::Kind::string ? paint_field_tile_from_base64(values->string) : std::nullopt;
    if (!tile) return "invalid Paint Field tile values";
    *grid.write(key) = *tile;
  }
  return std::nullopt;
}

}  // namespace vecto::core
