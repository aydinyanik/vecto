#pragma once
#include "vecto/core/paint_heal.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <vector>

// Spot Healing internals, shared by the solver's three parts:
//   paint_heal_solver.cpp  region, pyramid and the coarse-to-fine schedule
//   paint_heal_match.cpp   PatchMatch search and voting on one scale
//   paint_heal_blend.cpp   full-resolution composition: seams, tone and blend modes

namespace vecto::core::paint_heal {

inline constexpr int kLevelCount = 9;
inline constexpr int kMaximumPatchSize = 21;
// The fourth metric channel's value where the picture is transparent. Healing changes
// color and never the picture's shape: such pixels are neither healed nor used as sources.
inline constexpr std::uint8_t kTransparentTexture = 255;

struct Offset final {
  std::int16_t x{std::numeric_limits<std::int16_t>::min()};
  std::int16_t y{std::numeric_limits<std::int16_t>::min()};
  [[nodiscard]] bool valid() const noexcept { return x != std::numeric_limits<std::int16_t>::min(); }
  friend bool operator==(const Offset&, const Offset&) = default;
};

// One scale of the region. Scale `shift` has 1 cell per 2^shift layer pixels.
// A cell is covered if any pixel under it is, so `metric` of an uncovered cell is
// never contaminated by what the stroke is removing.
struct Level final {
  int width{}, height{}, shift{};
  // A patch is patch_size cells per side around its anchor: anchor - patch_before ..
  // anchor + patch_after.
  int patch_size{8}, patch_before{3}, patch_after{4};
  std::vector<std::uint8_t> metric;   // RGBA8 per cell; covered cells hold the current estimate
  std::vector<std::uint8_t> covered;  // 1 where the stroke covers the cell
  std::vector<std::int32_t> fresh;    // covered cells not yet known to the search state
  std::size_t covered_cells{};
  int x0{std::numeric_limits<int>::max()}, y0{std::numeric_limits<int>::max()}, x1{-1}, y1{-1};  // covered bounds

  // Search state, allocated on the first solve at this scale.
  std::vector<std::uint8_t> filled;  // the covered cell's estimate has been written
  std::vector<std::uint8_t> source;  // this anchor's patch avoids the stroke
  std::vector<std::uint8_t> target;  // this anchor's patch touches the stroke
  std::vector<Offset> offset;        // anchor to its best source anchor
  std::vector<std::uint32_t> cost;
  bool searched{};
  bool empty_sources_closed{};  // false again whenever the region grows

  [[nodiscard]] int index(int x, int y) const noexcept { return y * width + x; }
  [[nodiscard]] bool can_anchor(int x, int y) const noexcept {
    return x >= patch_before && y >= patch_before && x < width - patch_after && y < height - patch_after;
  }
};

// What a search may use, per scale.
struct MatchRules final {
  int radius{};            // first random search radius, cells
  int reach{};             // furthest a source may lie from its anchor, cells; 0 is unlimited
  int distance_span{1};    // distance at which a source has lost all its nearness advantage, cells
  std::uint64_t seed{};
  std::uint32_t random_bias{960};  // of 1024: how much a random candidate must beat the current match by
};

// Replaces the fourth metric channel of a block of cells with how busy the picture is
// there, or its top value where the picture is transparent. Comparing it stops smooth
// sources from looking like the safest match for textured surroundings.
void write_texture_channel(Level& level, int x0, int y0, int size);
// Fills `target`/`source` from `covered` (rebuild) or folds in `fresh` cells only.
void refresh_search_maps(Level& level);
// Hides a pseudo-random half of the sources for a non-zero variation.
void hide_sources(Level& level, std::uint32_t variation, int block_cells);
// Gives every target anchor without a usable offset one, from `parent` when possible.
void seed_offsets(Level& level, const Level* parent, const MatchRules& rules);
// Recomputes `cost` for every target anchor against the current estimate.
void refresh_costs(Level& level, const MatchRules& rules);
// One propagation and random search pass over all target anchors.
void match_pass(Level& level, const MatchRules& rules, int pass);
// Rewrites the estimate of covered cells from the anchors that overlap them.
void vote_metric(Level& level);
// Writes fresh covered cells' first estimate from the coarser scale, or from their
// surroundings at the coarsest one.
void estimate_fresh(Level& level, const Level* parent, const MatchRules& rules);

// Linear premultiplied picture tiles, read once when a vote needs them.
struct ColorTiles final {
  std::int64_t x0{}, y0{};  // first tile
  int width{}, height{};    // tiles
  std::vector<std::vector<float>> tiles;
  [[nodiscard]] const float* tile(std::int64_t tx, std::int64_t ty) const noexcept {
    const auto ix = tx - x0, iy = ty - y0;
    if (ix < 0 || iy < 0 || ix >= width || iy >= height) return nullptr;
    const auto& pixels = tiles[std::size_t(iy * width + ix)];
    return pixels.empty() ? nullptr : pixels.data();
  }
};

struct ComposeInput final {
  const Level* search{};        // finest searched scale
  const Level* full{};          // scale 0: covered pixels, one per layer pixel
  std::int64_t origin_x{}, origin_y{};  // layer pixel of cell (0, 0)
  const ColorTiles* color{};
  PaintHealOptions options;
  int thickness{};              // how thick the stroke is, layer pixels
};

// tile key -> linear premultiplied RGBA, kPaintTilePixels * 4
using HealedTiles = std::map<PaintTileKey, std::vector<float>>;

// Every picture tile the composition will read for this search state.
[[nodiscard]] std::vector<PaintTileKey> tiles_to_read(const ComposeInput& input);
// Builds the healed picture; `coverage` looks up the stroke's soft coverage.
void compose(const ComposeInput& input, const std::function<const float*(PaintTileKey)>& coverage, HealedTiles& healed);

}  // namespace vecto::core::paint_heal
