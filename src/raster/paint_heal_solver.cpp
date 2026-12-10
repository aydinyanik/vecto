#include "paint_heal_internal.hpp"
#include "paint_stroke_parallel.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {

using paint_heal::kLevelCount;
using paint_heal::Level;
using paint_heal::MatchRules;

// The search stops short of huge regions; composition still reaches full resolution.
constexpr std::size_t kMaximumRegionPixels = std::size_t(64) * 1024 * 1024;
constexpr std::size_t kMaximumSearchCells = std::size_t(32) * 1024 * 1024;
constexpr int kMaximumMargin = 1536;
constexpr int kMinimumMargin = 64;
constexpr int kCoarsestThickness = 8;
// How finely thickness is measured, in covered cells.
constexpr std::size_t kThicknessCells = 100'000;

[[nodiscard]] std::int64_t floor_div(std::int64_t value, std::int64_t divisor) noexcept {
  const auto quotient = value / divisor;
  return value % divisor < 0 ? quotient - 1 : quotient;
}

// Linear light to the 8-bit perceptual code the search compares.
const std::array<std::uint8_t, 4097>& encode_table() {
  static const auto table = [] {
    std::array<std::uint8_t, 4097> values{};
    for (std::size_t i = 0; i < values.size(); ++i) {
      const double linear = double(i) / 4096.0;
      const double encoded = linear <= .0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - .055;
      values[i] = static_cast<std::uint8_t>(std::clamp(encoded, 0.0, 1.0) * 255.0 + .5);
    }
    return values;
  }();
  return table;
}

// Layer-pixel rectangle, inclusive.
struct Bounds final {
  std::int64_t x0{std::numeric_limits<std::int64_t>::max()}, y0{std::numeric_limits<std::int64_t>::max()};
  std::int64_t x1{std::numeric_limits<std::int64_t>::min()}, y1{std::numeric_limits<std::int64_t>::min()};
  [[nodiscard]] bool empty() const noexcept { return x0 > x1; }
  void add(std::int64_t ax0, std::int64_t ay0, std::int64_t ax1, std::int64_t ay1) noexcept {
    x0 = std::min(x0, ax0);
    y0 = std::min(y0, ay0);
    x1 = std::max(x1, ax1);
    y1 = std::max(y1, ay1);
  }
};

// Whole tiles of the region.
struct TileRect final {
  std::int64_t x0{}, y0{};
  int width{}, height{};
  friend bool operator==(const TileRect&, const TileRect&) = default;
  [[nodiscard]] bool contains(const TileRect& other) const noexcept {
    return other.x0 >= x0 && other.y0 >= y0 && other.x0 + other.width <= x0 + width && other.y0 + other.height <= y0 + height;
  }
  [[nodiscard]] std::size_t pixels() const noexcept {
    return std::size_t(width) * std::size_t(height) * kPaintTilePixels;
  }
};

}  // namespace

struct PaintHealSolver::State final {
  PaintHealOptions options;
  RowReader read_row;
  TileRect region;
  std::array<Level, kLevelCount> levels;
  std::vector<std::uint8_t> tile_read;  // region tile's metric has been read
  paint_heal::ColorTiles color;
  paint_heal::HealedTiles healed;
  std::map<PaintTileKey, const float*> coverage;
  Bounds covered;
  int thickness{};
  int coarsest{};
  bool sources{};

  [[nodiscard]] int patch_size() const noexcept {
    return std::clamp(options.patch_size, 4, paint_heal::kMaximumPatchSize);
  }
  [[nodiscard]] std::int64_t origin_x() const noexcept { return region.x0 * kPaintTileSize; }
  [[nodiscard]] std::int64_t origin_y() const noexcept { return region.y0 * kPaintTileSize; }

  void allocate_levels(const TileRect& next);
  void read_tiles();
  void grow_region(const Bounds& wanted, int margin);
  void measure_thickness();
  [[nodiscard]] MatchRules rules(const Level& level) const noexcept;
  void search_level(int index, bool first_at_scale, const std::atomic<bool>* cancel);
};

void PaintHealSolver::State::allocate_levels(const TileRect& next) {
  const auto dx = (region.x0 - next.x0) * kPaintTileSize, dy = (region.y0 - next.y0) * kPaintTileSize;
  std::array<Level, kLevelCount> moved;
  for (int index = 0; index < kLevelCount; ++index) {
    auto& target = moved[std::size_t(index)];
    const auto& from = levels[std::size_t(index)];
    target.shift = index;
    target.patch_size = patch_size();
    target.patch_before = (patch_size() - 1) / 2;
    target.patch_after = patch_size() / 2;
    target.width = (next.width * kPaintTileSize) >> index;
    target.height = (next.height * kPaintTileSize) >> index;
    const auto cells = std::size_t(target.width) * std::size_t(target.height);
    target.metric.assign(cells * 4, 0);
    target.covered.assign(cells, 0);
    target.covered_cells = from.covered_cells;
    const bool searched = from.source.size() == std::size_t(from.width) * std::size_t(from.height) && from.width > 0;
    if (searched) {
      target.source.assign(cells, 1);
      target.target.assign(cells, 0);
      target.offset.assign(cells, paint_heal::Offset{});
      target.cost.assign(cells, std::numeric_limits<std::uint32_t>::max());
      target.filled.assign(cells, 0);
      target.searched = from.searched;
    }
    if (from.width == 0) continue;
    const int sx = int(dx >> index), sy = int(dy >> index);
    paint_stroke_parallel(std::size_t(from.height), cells, [&](std::size_t row) {
      const auto from_row = std::size_t(row) * std::size_t(from.width);
      const auto to_row = std::size_t(int(row) + sy) * std::size_t(target.width) + std::size_t(sx);
      const auto count = std::size_t(from.width);
      std::copy_n(from.metric.data() + from_row * 4, count * 4, target.metric.data() + to_row * 4);
      std::copy_n(from.covered.data() + from_row, count, target.covered.data() + to_row);
      if (searched) {
        std::copy_n(from.source.data() + from_row, count, target.source.data() + to_row);
        std::copy_n(from.target.data() + from_row, count, target.target.data() + to_row);
        std::copy_n(from.offset.data() + from_row, count, target.offset.data() + to_row);
        std::copy_n(from.cost.data() + from_row, count, target.cost.data() + to_row);
        std::copy_n(from.filled.data() + from_row, count, target.filled.data() + to_row);
      }
    });
    if (from.x0 <= from.x1) {
      target.x0 = from.x0 + sx;
      target.y0 = from.y0 + sy;
      target.x1 = from.x1 + sx;
      target.y1 = from.y1 + sy;
    }
    target.fresh.reserve(from.fresh.size());
    for (const auto cell : from.fresh) {
      const int x = cell % from.width, y = cell / from.width;
      target.fresh.push_back((y + sy) * target.width + x + sx);
    }
  }
  levels = std::move(moved);
  // Tiles already read keep their place; the color tiles restart empty.
  std::vector<std::uint8_t> read(std::size_t(next.width) * std::size_t(next.height), 0);
  if (region.width > 0) {
    for (int y = 0; y < region.height; ++y) {
      for (int x = 0; x < region.width; ++x) {
        if (!tile_read[std::size_t(y * region.width + x)]) continue;
        const auto nx = region.x0 + x - next.x0, ny = region.y0 + y - next.y0;
        read[std::size_t(ny * next.width + nx)] = 1;
      }
    }
  }
  tile_read = std::move(read);
  region = next;
  color = {};
}

// Reads tiles the region gained and averages them down each scale. Tiles align with
// every scale, so each builds alone, and a covered cell's value never matters.
void PaintHealSolver::State::read_tiles() {
  std::vector<std::size_t> pending;
  for (std::size_t i = 0; i < tile_read.size(); ++i)
    if (!tile_read[i]) pending.push_back(i);
  const auto& encode = encode_table();
  paint_stroke_parallel(pending.size(), pending.size() * kPaintTilePixels * 2, [&](std::size_t item) {
    const auto tile = pending[item];
    const int tx = int(tile % std::size_t(region.width)), ty = int(tile / std::size_t(region.width));
    std::vector<float> row(std::size_t(kPaintTileSize) * 4);
    auto& full = levels[0];
    const int cx0 = tx * kPaintTileSize, cy0 = ty * kPaintTileSize;
    for (int y = 0; y < kPaintTileSize; ++y) {
      read_row(origin_x() + cx0, origin_y() + cy0 + y, kPaintTileSize, row.data());
      auto* out = full.metric.data() + std::size_t(full.index(cx0, cy0 + y)) * 4;
      for (int x = 0; x < kPaintTileSize; ++x) {
        const float* pixel = row.data() + std::size_t(x) * 4;
        for (int c = 0; c < 3; ++c) {
          const auto code = static_cast<std::size_t>(std::clamp(pixel[c], 0.F, 1.F) * 4096.F + .5F);
          out[x * 4 + c] = encode[code];
        }
        out[x * 4 + 3] = static_cast<std::uint8_t>(std::clamp(pixel[3], 0.F, 1.F) * 255.F + .5F);
      }
    }
    // Coarser scales average alpha too; texture replaces it once every scale is built.
    for (int index = 1; index < kLevelCount; ++index) {
      const auto& fine = levels[std::size_t(index - 1)];
      auto& coarse = levels[std::size_t(index)];
      const int size = kPaintTileSize >> index;
      const int ox = tx * size, oy = ty * size;
      for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
          const auto* a = fine.metric.data() + std::size_t(fine.index((ox + x) * 2, (oy + y) * 2)) * 4;
          const auto* b = a + std::ptrdiff_t(fine.width) * 4;
          auto* out = coarse.metric.data() + std::size_t(coarse.index(ox + x, oy + y)) * 4;
          for (int c = 0; c < 4; ++c)
            out[c] = static_cast<std::uint8_t>((int(a[c]) + int(a[c + 4]) + int(b[c]) + int(b[c + 4]) + 2) / 4);
        }
      }
    }
    for (int index = kLevelCount - 1; index >= 0; --index) {
      auto& level = levels[std::size_t(index)];
      const int size = kPaintTileSize >> index;
      paint_heal::write_texture_channel(level, tx * size, ty * size, size);
    }
  });
  for (const auto tile : pending) tile_read[tile] = 1;
}

void PaintHealSolver::State::grow_region(const Bounds& wanted, int margin) {
  if (wanted.empty()) return;
  for (;; margin /= 2) {
    TileRect next;
    next.x0 = floor_div(wanted.x0 - margin, kPaintTileSize);
    next.y0 = floor_div(wanted.y0 - margin, kPaintTileSize);
    next.width = int(floor_div(wanted.x1 + margin, kPaintTileSize) - next.x0 + 1);
    next.height = int(floor_div(wanted.y1 + margin, kPaintTileSize) - next.y0 + 1);
    if (region.width > 0) {
      const auto right = std::max(next.x0 + next.width, region.x0 + region.width);
      const auto bottom = std::max(next.y0 + next.height, region.y0 + region.height);
      next.x0 = std::min(next.x0, region.x0);
      next.y0 = std::min(next.y0, region.y0);
      next.width = int(right - next.x0);
      next.height = int(bottom - next.y0);
    }
    if (next.pixels() > kMaximumRegionPixels && margin > kMinimumMargin) continue;
    if (region == next) return;
    allocate_levels(next);
    read_tiles();
    return;
  }
}

// How thick the covered area is, by a chamfer distance on a scale small enough to measure.
void PaintHealSolver::State::measure_thickness() {
  int index = 0;
  while (index + 1 < kLevelCount && levels[std::size_t(index)].covered_cells > kThicknessCells) ++index;
  const auto& level = levels[std::size_t(index)];
  if (level.x0 > level.x1) return;
  const int width = level.x1 - level.x0 + 3, height = level.y1 - level.y0 + 3;
  std::vector<int> distance(std::size_t(width) * std::size_t(height), 0);
  for (int y = 1; y < height - 1; ++y)
    for (int x = 1; x < width - 1; ++x)
      if (level.covered[std::size_t(level.index(level.x0 + x - 1, level.y0 + y - 1))])
        distance[std::size_t(y * width + x)] = 1 << 20;
  const auto at = [&](int x, int y) -> int& { return distance[std::size_t(y * width + x)]; };
  for (int y = 1; y < height - 1; ++y)
    for (int x = 1; x < width - 1; ++x)
      if (at(x, y))
        at(x, y) = std::min({at(x, y), at(x - 1, y) + 3, at(x, y - 1) + 3, at(x - 1, y - 1) + 4, at(x + 1, y - 1) + 4});
  int deepest = 0;
  for (int y = height - 2; y >= 1; --y) {
    for (int x = width - 2; x >= 1; --x) {
      if (!at(x, y)) continue;
      at(x, y) = std::min({at(x, y), at(x + 1, y) + 3, at(x, y + 1) + 3, at(x + 1, y + 1) + 4, at(x - 1, y + 1) + 4});
      deepest = std::max(deepest, at(x, y));
    }
  }
  // Chamfer units are thirds of a cell; the stroke is twice as thick as its deepest point.
  thickness = std::max(thickness, (deepest * 2 / 3 + 1) << level.shift);
  // Solve from the scale where the stroke is about one patch thick. Starting coarser than
  // this leaves too little picture per cell to tell sources apart.
  coarsest = 0;
  const int thick_enough = std::max(patch_size(), kCoarsestThickness);
  while (coarsest + 1 < kLevelCount && (thickness >> coarsest) > thick_enough) ++coarsest;
}

MatchRules PaintHealSolver::State::rules(const Level& level) const noexcept {
  MatchRules result;
  result.seed = 0x5EEDULL + std::uint64_t(options.variation) * 0x10001ULL;
  // Runs from one source copy real detail unchanged, while a patchwork of near-ties
  // averages it away: a random candidate must win by this much (of 1024) to break a run.
  result.random_bias = 1024 - static_cast<std::uint32_t>(std::clamp(options.coherence, 0.0, 1.0) * 128.0);
  // Detail close to the stroke tends to belong there.
  result.distance_span = std::max((thickness * 6) >> level.shift, level.patch_size);
  // The first scale roams widely; finer scales only polish what it found.
  result.radius = level.shift == coarsest ? std::max(level.width, level.height) / 2 : 16;
  if (options.type != PaintHealType::content_aware) {
    // Right beside the stroke: just far enough for a whole patch to clear it.
    result.reach = ((thickness + 32) >> level.shift) + level.patch_size;
    result.radius = std::min(result.radius, result.reach);
  }
  return result;
}

void PaintHealSolver::State::search_level(int index, bool first_at_scale, const std::atomic<bool>* cancel) {
  auto& level = levels[std::size_t(index)];
  const Level* parent = index + 1 < kLevelCount && index < coarsest ? &levels[std::size_t(index + 1)] : nullptr;
  const auto rule = rules(level);
  const bool had_fresh = !level.fresh.empty() || level.source.empty();
  paint_heal::refresh_search_maps(level);
  if (first_at_scale && options.variation != 0) paint_heal::hide_sources(level, options.variation, std::max(thickness >> index, 8));
  paint_heal::estimate_fresh(level, parent, rule);
  if (!had_fresh && level.searched) return;
  paint_heal::seed_offsets(level, parent, rule);
  // Early scales work out the structure; the last ones only keep it sharp. A scale that
  // already has a solution only needs to take in what is new.
  const bool coarse = index == coarsest;
  int rounds = coarse ? 6 : index == 0 ? 1 : 2;
  int passes = coarse ? 3 : 2;
  if (level.searched) {
    rounds = 1;
    passes = 1;
  }
  int pass = 0;
  for (int round = 0; round < rounds; ++round) {
    if (cancel && cancel->load(std::memory_order_relaxed)) return;
    paint_heal::refresh_costs(level, rule);
    for (int i = 0; i < passes; ++i) paint_heal::match_pass(level, rule, pass++);
    paint_heal::vote_metric(level);
  }
  paint_heal::refresh_costs(level, rule);
  level.searched = true;
}

PaintHealSolver::PaintHealSolver(PaintHealOptions options, RowReader read_row) : state_(std::make_unique<State>()) {
  state_->options = options;
  state_->read_row = std::move(read_row);
}

PaintHealSolver::~PaintHealSolver() = default;

void PaintHealSolver::update(std::span<const PaintHealCoverage> tiles) {
  auto& state = *state_;
  Bounds changed = state.covered;
  for (const auto& tile : tiles) {
    state.coverage[tile.key] = tile.mask;
    if (tile.changed[0] > tile.changed[2]) continue;
    const std::int64_t ox = std::int64_t(tile.key.x) * kPaintTileSize, oy = std::int64_t(tile.key.y) * kPaintTileSize;
    changed.add(ox + tile.changed[0], oy + tile.changed[1], ox + tile.changed[2], oy + tile.changed[3]);
  }
  if (changed.empty()) return;
  state.covered = changed;
  const int margin = std::clamp(state.thickness * 2 + kMinimumMargin, kMinimumMargin, kMaximumMargin);
  state.grow_region(changed, margin);

  // New pixels: found in parallel by tile, then carried up the scales one at a time.
  auto& full = state.levels[0];
  std::vector<std::vector<std::int32_t>> found(tiles.size());
  paint_stroke_parallel(tiles.size(), tiles.size() * kPaintTilePixels / 4, [&](std::size_t item) {
    const auto& tile = tiles[item];
    if (tile.changed[0] > tile.changed[2]) return;
    const auto ox = std::int64_t(tile.key.x) * kPaintTileSize - state.origin_x();
    const auto oy = std::int64_t(tile.key.y) * kPaintTileSize - state.origin_y();
    for (int y = tile.changed[1]; y <= tile.changed[3]; ++y) {
      const auto* row = tile.mask + std::size_t(y) * kPaintTileSize;
      for (int x = tile.changed[0]; x <= tile.changed[2]; ++x) {
        if (row[x] <= 0.F) continue;
        const auto cell = (oy + y) * full.width + ox + x;
        if (full.covered[std::size_t(cell)]) continue;
        // Nothing to heal on empty pixels: the stroke leaves the picture's shape alone.
        if (state.options.keeps_shape && full.metric[std::size_t(cell) * 4 + 3] == paint_heal::kTransparentTexture) continue;
        full.covered[std::size_t(cell)] = 1;
        found[item].push_back(static_cast<std::int32_t>(cell));
      }
    }
  });
  for (const auto& list : found) {
    for (const auto cell : list) {
      const int x = cell % full.width, y = cell / full.width;
      for (int index = 0; index < kLevelCount; ++index) {
        auto& level = state.levels[std::size_t(index)];
        const int cx = x >> index, cy = y >> index;
        const auto at = std::size_t(level.index(cx, cy));
        if (index > 0 && level.covered[at]) break;
        level.covered[at] = 1;
        ++level.covered_cells;
        level.x0 = std::min(level.x0, cx);
        level.y0 = std::min(level.y0, cy);
        level.x1 = std::max(level.x1, cx);
        level.y1 = std::max(level.y1, cy);
        if (!level.source.empty()) level.fresh.push_back(static_cast<std::int32_t>(at));
      }
    }
  }
  state.measure_thickness();
  state.grow_region(changed, std::clamp(state.thickness * 2 + kMinimumMargin, kMinimumMargin, kMaximumMargin));
}

int PaintHealSolver::solve(std::size_t pixel_budget, const std::atomic<bool>* cancel) {
  auto& state = *state_;
  if (state.levels[0].covered_cells == 0) return -1;
  // A picture with nothing in it has nothing to offer. Transparent cells hold the top
  // value in the fourth channel, and the search keeps its covered cells out of this.
  const auto& top = state.levels[std::size_t(state.coarsest)];
  state.sources = false;
  for (std::size_t cell = 0; cell < top.covered.size() && !state.sources; ++cell)
    state.sources = !top.covered[cell] && top.metric[cell * 4 + 3] != paint_heal::kTransparentTexture;
  if (!state.sources) return -1;
  // The finest scale that fits the budget, and the memory bound.
  int finest = 0;
  while (finest < state.coarsest) {
    const auto& level = state.levels[std::size_t(finest)];
    const bool over_budget = pixel_budget != 0 && level.covered_cells > pixel_budget;
    const bool too_large = std::size_t(level.width) * std::size_t(level.height) > kMaximumSearchCells;
    if (!over_budget && !too_large) break;
    ++finest;
  }
  for (int index = state.coarsest; index >= finest; --index) {
    const bool first = state.levels[std::size_t(index)].source.empty();
    state.search_level(index, first, cancel);
    if (cancel && cancel->load(std::memory_order_relaxed)) return -1;
  }

  paint_heal::ComposeInput input;
  input.search = &state.levels[std::size_t(finest)];
  input.full = &state.levels[0];
  input.origin_x = state.origin_x();
  input.origin_y = state.origin_y();
  input.color = &state.color;
  input.options = state.options;
  input.thickness = state.thickness;

  // Read each picture tile the composition needs once, then share it read-only.
  auto& color = state.color;
  if (color.tiles.empty()) {
    color.x0 = state.region.x0;
    color.y0 = state.region.y0;
    color.width = state.region.width;
    color.height = state.region.height;
    color.tiles.resize(std::size_t(color.width) * std::size_t(color.height));
  }
  const auto needed = paint_heal::tiles_to_read(input);
  std::vector<std::size_t> reads;
  for (const auto& key : needed) {
    const auto at = std::size_t((key.y - color.y0) * color.width + (key.x - color.x0));
    if (at < color.tiles.size() && color.tiles[at].empty()) reads.push_back(at);
  }
  paint_stroke_parallel(reads.size(), reads.size() * kPaintTilePixels, [&](std::size_t item) {
    const auto at = reads[item];
    auto& pixels = color.tiles[at];
    pixels.resize(kPaintTilePixels * 4);
    const auto ox = (color.x0 + std::int64_t(at % std::size_t(color.width))) * kPaintTileSize;
    const auto oy = (color.y0 + std::int64_t(at / std::size_t(color.width))) * kPaintTileSize;
    for (int y = 0; y < kPaintTileSize; ++y)
      state.read_row(ox, oy + y, kPaintTileSize, pixels.data() + std::size_t(y) * kPaintTileSize * 4);
  });
  paint_heal::compose(input, [&](PaintTileKey key) -> const float* {
    const auto found = state.coverage.find(key);
    return found == state.coverage.end() ? nullptr : found->second;
  }, state.healed);
  return finest;
}

const float* PaintHealSolver::healed_tile(PaintTileKey key) const {
  const auto found = state_->healed.find(key);
  return found == state_->healed.end() ? nullptr : found->second.data();
}

bool PaintHealSolver::applies_coverage() const noexcept { return state_->options.blend == PaintHealBlend::replace; }
bool PaintHealSolver::has_sources() const noexcept { return state_->sources; }

}  // namespace vecto::core
