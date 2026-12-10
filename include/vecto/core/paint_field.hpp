#pragma once

#include "vecto/core/document_value_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {

// Painted influence as an adaptively sampled field: a sparse quadtree of tiles in
// the Field's local space. Level L has cells of 2^L local units. Each tile holds
// 33x33 corner samples (32x32 cells), or one value when uniform. Finer tiles
// override coarser ones; after each stroke, tiles that a coarser level reproduces
// within tolerance are merged away, so detail follows the painted content.
inline constexpr int kPaintFieldTileCells = 32;
inline constexpr int kPaintFieldTileSamples = kPaintFieldTileCells + 1;
inline constexpr std::int32_t kPaintFieldMinLevel = -10;
inline constexpr std::int32_t kPaintFieldMaxLevel = 16;
inline constexpr std::size_t kMaxPaintFieldTiles = 16384;
inline constexpr double kMaxPaintFieldBlur = 1'000'000.0;

struct PaintFieldTileKey final {
  std::int32_t level{}, x{}, y{};
  friend bool operator==(const PaintFieldTileKey&, const PaintFieldTileKey&) = default;
  friend auto operator<=>(const PaintFieldTileKey&, const PaintFieldTileKey&) = default;
};
struct PaintFieldTileKeyHash final {
  std::size_t operator()(const PaintFieldTileKey& key) const noexcept {
    std::uint64_t h = static_cast<std::uint32_t>(key.level) * 0x9e3779b97f4a7c15ull;
    h ^= static_cast<std::uint32_t>(key.x) + 0x632be59bd9b4e019ull + (h << 6) + (h >> 2);
    h ^= static_cast<std::uint32_t>(key.y) + 0x85ebca77c2b2ae63ull + (h << 6) + (h >> 2);
    return static_cast<std::size_t>(h);
  }
};
// 16-bit linear corner samples, 0 = none and 65535 = full influence, row-major.
using PaintFieldTile = std::array<std::uint16_t, kPaintFieldTileSamples * kPaintFieldTileSamples>;

// A tile is either sampled or uniform (no sample storage).
struct PaintFieldNode final {
  std::shared_ptr<const PaintFieldTile> samples;
  std::uint16_t uniform{};
  [[nodiscard]] double at(int sx, int sy) const noexcept {
    return (samples ? (*samples)[static_cast<std::size_t>(sy * kPaintFieldTileSamples + sx)] : uniform) / 65535.0;
  }
};

[[nodiscard]] inline double paint_field_cell_size(std::int32_t level) noexcept { return std::ldexp(1.0, level); }
[[nodiscard]] inline double paint_field_tile_extent(std::int32_t level) noexcept {
  return paint_field_cell_size(level) * kPaintFieldTileCells;
}
[[nodiscard]] inline std::int64_t paint_field_floor_div(std::int64_t value, std::int64_t divisor) noexcept {
  return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}
[[nodiscard]] inline std::uint16_t paint_field_quantize(double value) noexcept {
  return static_cast<std::uint16_t>(std::lround(std::clamp(value, 0.0, 1.0) * 65535.0));
}

// Soft round falloff: full inside radius * hardness, smoothstep to zero at radius.
[[nodiscard]] inline double paint_field_falloff(double distance, double radius, double hardness) noexcept {
  if (!(distance < radius)) return 0.0;
  const double inner = radius * std::clamp(hardness, 0.0, 1.0);
  if (distance <= inner) return 1.0;
  const double t = (distance - inner) / (radius - inner);
  return 1.0 - t * t * (3.0 - 2.0 * t);
}

// Value type with copy-on-write tiles: Document copies share unchanged tiles.
class PaintFieldGrid final {
 public:
  [[nodiscard]] std::size_t size() const noexcept { return nodes_.size(); }
  [[nodiscard]] bool empty() const noexcept { return nodes_.empty(); }
  [[nodiscard]] const std::vector<std::int32_t>& levels() const noexcept { return levels_; }
  [[nodiscard]] const PaintFieldNode* find(const PaintFieldTileKey& key) const noexcept {
    const auto found = nodes_.find(key);
    return found == nodes_.end() ? nullptr : &found->second;
  }
  // Uniquely owned samples for writing, or nullptr beyond the tile budget.
  PaintFieldTile* write(const PaintFieldTileKey& key, const std::function<PaintFieldTile()>& initialize = {}) {
    auto found = nodes_.find(key);
    if (found == nodes_.end()) {
      if (!admit(key)) return nullptr;
      found = nodes_.emplace(key, PaintFieldNode{std::make_shared<PaintFieldTile>(initialize ? initialize() : PaintFieldTile{})}).first;
    } else if (!found->second.samples) {
      PaintFieldTile tile; tile.fill(found->second.uniform);
      found->second.samples = std::make_shared<PaintFieldTile>(tile);
    } else if (found->second.samples.use_count() != 1) {
      found->second.samples = std::make_shared<PaintFieldTile>(*found->second.samples);
    }
    return const_cast<PaintFieldTile*>(found->second.samples.get());
  }
  bool set_uniform(const PaintFieldTileKey& key, std::uint16_t value) {
    auto found = nodes_.find(key);
    if (found == nodes_.end()) {
      if (!admit(key)) return false;
      nodes_.emplace(key, PaintFieldNode{{}, value});
    } else found->second = {{}, value};
    return true;
  }
  void erase(const PaintFieldTileKey& key) {
    if (!nodes_.erase(key)) return;
    if (std::ranges::none_of(nodes_, [&](const auto& node) { return node.first.level == key.level; }))
      std::erase(levels_, key.level);
  }
  void clear() noexcept { nodes_.clear(); levels_.clear(); }
  // Deterministic order for serialization.
  [[nodiscard]] std::vector<std::pair<PaintFieldTileKey, const PaintFieldNode*>> sorted() const {
    std::vector<std::pair<PaintFieldTileKey, const PaintFieldNode*>> result;
    result.reserve(nodes_.size());
    for (const auto& [key, node] : nodes_) result.emplace_back(key, &node);
    std::ranges::sort(result, {}, &std::pair<PaintFieldTileKey, const PaintFieldNode*>::first);
    return result;
  }
  // Local-space bounds of all tiles, or nullopt when nothing is painted.
  [[nodiscard]] std::optional<Rect> bounds() const noexcept {
    std::optional<Rect> result;
    for (const auto& [key, node] : nodes_) {
      const double extent = paint_field_tile_extent(key.level);
      const Rect rect{key.x * extent, key.y * extent, extent, extent};
      if (!result) { result = rect; continue; }
      const double right = std::max(result->x + result->width, rect.x + rect.width);
      const double bottom = std::max(result->y + result->height, rect.y + rect.height);
      result->x = std::min(result->x, rect.x); result->y = std::min(result->y, rect.y);
      result->width = right - result->x; result->height = bottom - result->y;
    }
    return result;
  }
  friend bool operator==(const PaintFieldGrid& a, const PaintFieldGrid& b) {
    if (a.nodes_.size() != b.nodes_.size()) return false;
    for (const auto& [key, node] : a.nodes_) {
      const auto other = b.nodes_.find(key);
      if (other == b.nodes_.end()) return false;
      const auto& o = other->second;
      if (node.samples == o.samples && node.uniform == o.uniform) continue;
      for (int i = 0; i < kPaintFieldTileSamples * kPaintFieldTileSamples; ++i)
        if (node.at(i % kPaintFieldTileSamples, i / kPaintFieldTileSamples) !=
            o.at(i % kPaintFieldTileSamples, i / kPaintFieldTileSamples)) return false;
    }
    return true;
  }

 private:
  bool admit(const PaintFieldTileKey& key) {
    if (nodes_.size() >= kMaxPaintFieldTiles || key.level < kPaintFieldMinLevel || key.level > kPaintFieldMaxLevel)
      return false;
    if (std::ranges::find(levels_, key.level) == levels_.end()) {
      levels_.push_back(key.level);
      std::ranges::sort(levels_);
    }
    return true;
  }
  std::unordered_map<PaintFieldTileKey, PaintFieldNode, PaintFieldTileKeyHash> nodes_;
  std::vector<std::int32_t> levels_; // Ascending: finest first.
};

// Bilinear value at `local` from the finest tile covering it. `finer_than`
// excludes levels at or below it, which gives the coarser reconstruction a
// tile would fall back to if it were removed.
[[nodiscard]] inline double sample_paint_field_grid(const PaintFieldGrid& grid, Point local,
                                                    std::int32_t finer_than = kPaintFieldMinLevel - 1) noexcept {
  for (const auto level : grid.levels()) {
    if (level <= finer_than) continue;
    const double extent = paint_field_tile_extent(level);
    const double tx = std::floor(local.x / extent), ty = std::floor(local.y / extent);
    if (!std::isfinite(tx) || !std::isfinite(ty) ||
        tx < -0x1p31 || tx >= 0x1p31 || ty < -0x1p31 || ty >= 0x1p31)
      continue;
    const auto* node = grid.find({level, static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)});
    if (!node) continue;
    if (!node->samples) return node->uniform / 65535.0;
    const double cell = paint_field_cell_size(level);
    const double u = std::clamp(local.x / cell - tx * kPaintFieldTileCells, 0.0, double(kPaintFieldTileCells));
    const double v = std::clamp(local.y / cell - ty * kPaintFieldTileCells, 0.0, double(kPaintFieldTileCells));
    const int i = std::min(static_cast<int>(u), kPaintFieldTileCells - 1);
    const int j = std::min(static_cast<int>(v), kPaintFieldTileCells - 1);
    const double fx = u - i, fy = v - j;
    const double top = node->at(i, j) * (1.0 - fx) + node->at(i + 1, j) * fx;
    const double bottom = node->at(i, j + 1) * (1.0 - fx) + node->at(i + 1, j + 1) * fx;
    return top * (1.0 - fy) + bottom * fy;
  }
  return 0.0;
}

// Field Blur softens the painted result at sampling time with a 9-tap tent.
[[nodiscard]] inline double sample_paint_field(const PaintFieldGrid& grid, Point local, double blur = 0.0) noexcept {
  if (grid.empty()) return 0.0;
  if (!(blur > 0.0)) return sample_paint_field_grid(grid, local);
  double total = 4.0 * sample_paint_field_grid(grid, local);
  const double d = blur * 0.5;
  for (const auto [x, y, w] : std::array<std::array<double, 3>, 8>{{{d, 0, 2}, {-d, 0, 2}, {0, d, 2}, {0, -d, 2},
                                                                    {d, d, 1}, {-d, d, 1}, {d, -d, 1}, {-d, -d, 1}}})
    total += w * sample_paint_field_grid(grid, {local.x + x, local.y + y});
  return std::clamp(total / 16.0, 0.0, 1.0);
}

[[nodiscard]] inline bool valid_paint_field_grid(const PaintFieldGrid& grid) noexcept {
  return grid.size() <= kMaxPaintFieldTiles && std::ranges::all_of(grid.levels(), [](std::int32_t level) {
    return level >= kPaintFieldMinLevel && level <= kPaintFieldMaxLevel;
  });
}

}  // namespace vecto::core
