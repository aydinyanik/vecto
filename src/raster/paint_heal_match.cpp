#include "paint_heal_internal.hpp"
#include "paint_stroke_parallel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define VECTO_HEAL_SSE2 1
#endif

namespace vecto::core::paint_heal {
namespace {

// A far source of equal quality loses to a near one: past `distance_span` cells it
// counts this much (of 1024) worse.
constexpr std::uint32_t kDistancePenalty = 400;
constexpr int kBlockCells = 32;

[[nodiscard]] std::uint64_t mix(std::uint64_t value) noexcept {
  value ^= value >> 33;
  value *= 0xff51afd7ed558ccdULL;
  value ^= value >> 33;
  value *= 0xc4ceb9fe1a85ec53ULL;
  return value ^ (value >> 33);
}

struct Random final {
  std::uint64_t state;
  std::uint32_t next() noexcept {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return static_cast<std::uint32_t>(state >> 32);
  }
  // Uniform in -radius .. radius.
  int around(int radius) noexcept {
    const auto span = static_cast<std::uint64_t>(radius) * 2 + 1;
    return static_cast<int>((static_cast<std::uint64_t>(next()) * span) >> 32) - radius;
  }
};

// Sum of squared differences of two square patches, abandoned once it passes `limit`.
[[nodiscard]] std::uint32_t patch_cost(const std::uint8_t* a, const std::uint8_t* b, std::ptrdiff_t stride, int size,
                                       std::uint32_t limit) noexcept {
  std::uint32_t total = 0;
  const int bytes = size * 4;
#if defined(VECTO_HEAL_SSE2)
  const __m128i zero = _mm_setzero_si128();
#endif
  for (int row = 0; row < size; ++row) {
    int i = 0;
#if defined(VECTO_HEAL_SSE2)
    __m128i sum = zero;
    for (; i + 16 <= bytes; i += 16) {
      const __m128i left = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a + i));
      const __m128i right = _mm_loadu_si128(reinterpret_cast<const __m128i*>(b + i));
      const __m128i low = _mm_sub_epi16(_mm_unpacklo_epi8(left, zero), _mm_unpacklo_epi8(right, zero));
      const __m128i high = _mm_sub_epi16(_mm_unpackhi_epi8(left, zero), _mm_unpackhi_epi8(right, zero));
      sum = _mm_add_epi32(sum, _mm_madd_epi16(low, low));
      sum = _mm_add_epi32(sum, _mm_madd_epi16(high, high));
    }
    sum = _mm_add_epi32(sum, _mm_shuffle_epi32(sum, 0x4E));
    sum = _mm_add_epi32(sum, _mm_shuffle_epi32(sum, 0xB1));
    total += static_cast<std::uint32_t>(_mm_cvtsi128_si32(sum));
#endif
    for (; i < bytes; ++i) {
      const int difference = int(a[i]) - int(b[i]);
      total += static_cast<std::uint32_t>(difference * difference);
    }
    a += stride;
    b += stride;
    if ((row & 1) != 0 && total >= limit) return total;
  }
  return total;
}

[[nodiscard]] const std::uint8_t* patch_origin(const Level& level, int x, int y) noexcept {
  return level.metric.data() + std::ptrdiff_t(level.index(x - level.patch_before, y - level.patch_before)) * 4;
}

[[nodiscard]] std::uint32_t with_distance(std::uint32_t cost, Offset offset, int span) noexcept {
  const auto distance = static_cast<std::uint64_t>(std::abs(int(offset.x)) + std::abs(int(offset.y)));
  const auto scale = 1024 + std::min<std::uint64_t>(kDistancePenalty, distance * kDistancePenalty / std::uint64_t(span));
  const auto scaled = (static_cast<std::uint64_t>(cost) * scale) >> 10;
  return static_cast<std::uint32_t>(std::min<std::uint64_t>(scaled, std::numeric_limits<std::uint32_t>::max()));
}

[[nodiscard]] bool usable(const Level& level, const MatchRules& rules, int x, int y, Offset offset) noexcept {
  if (rules.reach > 0 && (std::abs(int(offset.x)) > rules.reach || std::abs(int(offset.y)) > rules.reach)) return false;
  const int sx = x + offset.x, sy = y + offset.y;
  return level.can_anchor(sx, sy) && level.source[std::size_t(level.index(sx, sy))] != 0;
}

// Calls task(block index, x0, y0, x1, y1) for covered-area blocks of one checkerboard
// colour at a time. A block writes only its own anchors and reads neighbours that are
// frozen during its colour, so the result does not depend on how lanes interleave.
template <typename Task>
void for_blocks_checkered(const Level& level, std::size_t work, const Task& task) {
  const int margin = level.patch_after;
  const int x0 = std::max(level.x0 - margin, 0), y0 = std::max(level.y0 - margin, 0);
  const int x1 = std::min(level.x1 + margin, level.width - 1), y1 = std::min(level.y1 + margin, level.height - 1);
  if (x0 > x1 || y0 > y1) return;
  const int across = (x1 - x0) / kBlockCells + 1, down = (y1 - y0) / kBlockCells + 1;
  for (int colour = 0; colour < 2; ++colour) {
    std::vector<int> blocks;
    blocks.reserve(std::size_t(across * down) / 2 + 1);
    for (int j = 0; j < down; ++j)
      for (int i = 0; i < across; ++i)
        if (((i + j) & 1) == colour) blocks.push_back(j * across + i);
    paint_stroke_parallel(blocks.size(), work / 2, [&](std::size_t item) {
      const int block = blocks[item], i = block % across, j = block / across;
      const int bx0 = x0 + i * kBlockCells, by0 = y0 + j * kBlockCells;
      task(block, bx0, by0, std::min(bx0 + kBlockCells - 1, x1), std::min(by0 + kBlockCells - 1, y1));
    });
  }
}

// The coarsest scale's first estimate: exemplar filling from the outside in. Each cell on
// the current edge of the unknown area takes the centre of the source patch that best fits
// what is known around it, so tone and structure continue from the surroundings. Comparing
// known cells only matters: any smooth guess of the unknown would favour bland sources.
void peel_inward(Level& level, const MatchRules& rules) {
  // About exp(-d^2 / 8), of 255, by horizontal and vertical distance.
  static constexpr std::array<std::array<std::uint8_t, 5>, 5> kNearWeights{{
      {255, 225, 155, 83, 34},
      {225, 199, 137, 73, 30},
      {155, 137, 94, 50, 21},
      {83, 73, 50, 27, 11},
      {34, 30, 21, 11, 5},
  }};
  const int width = level.width;
  std::vector<std::int32_t> sources;
  for (int y = level.patch_before; y < level.height - level.patch_after; ++y) {
    for (int x = level.patch_before; x < width - level.patch_after; ++x) {
      if (level.source[std::size_t(level.index(x, y))]) sources.push_back(level.index(x, y));
    }
  }
  if (sources.empty()) return;
  // A regular thinning keeps the cost bounded; propagation and the search passes that
  // follow find the exact match near the best of these.
  constexpr std::size_t kMaximumSources = 4096;
  const std::size_t stride = std::max<std::size_t>(sources.size() / kMaximumSources, 1);
  const auto known = [&](std::size_t cell) { return !level.covered[cell] || level.filled[cell]; };

  for (;;) {
    std::vector<std::int32_t> shell;
    for (int y = level.y0; y <= level.y1; ++y) {
      for (int x = level.x0; x <= level.x1; ++x) {
        const auto cell = std::size_t(level.index(x, y));
        if (!level.covered[cell] || level.filled[cell]) continue;
        bool edge = false;
        for (int dy = -1; dy <= 1 && !edge; ++dy) {
          for (int dx = -1; dx <= 1 && !edge; ++dx) {
            const int sx = x + dx, sy = y + dy;
            if (sx >= 0 && sy >= 0 && sx < width && sy < level.height && known(std::size_t(level.index(sx, sy)))) edge = true;
          }
        }
        if (edge) shell.push_back(level.index(x, y));
      }
    }
    if (shell.empty()) return;
    std::vector<std::array<std::uint8_t, 4>> chosen(shell.size());
    std::vector<Offset> chosen_offsets(shell.size());
    paint_stroke_parallel(shell.size(), shell.size() * sources.size() / stride, [&](std::size_t item) {
      const int cell = shell[item], x = cell % width, y = cell / width;
      chosen_offsets[item] = level.offset[std::size_t(cell)];
      // The known cells around this one.
      struct Around final {
        std::int8_t x, y;
        std::uint8_t weight;
      };
      std::array<Around, kMaximumPatchSize * kMaximumPatchSize> around;
      std::size_t count = 0;
      for (int dy = -level.patch_before; dy <= level.patch_after; ++dy) {
        for (int dx = -level.patch_before; dx <= level.patch_after; ++dx) {
          const int sx = x + dx, sy = y + dy;
          if (sx < 0 || sy < 0 || sx >= width || sy >= level.height) continue;
          if (!known(std::size_t(level.index(sx, sy)))) continue;
          // What touches the cell says the most about it; a coarse patch spans many objects.
          around[count++] = {std::int8_t(dx), std::int8_t(dy), kNearWeights[std::size_t(std::min(std::abs(dx), 4))][std::size_t(std::min(std::abs(dy), 4))]};
        }
      }
      std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
      int best_source = -1;
      const auto score = [&](int source) {
        const int sx = source % width, sy = source / width;
        if (rules.reach > 0 && (std::abs(sx - x) > rules.reach || std::abs(sy - y) > rules.reach)) return;
        std::uint64_t total = 0;
        for (std::size_t i = 0; i < count && total < best; ++i) {
          const auto* a = level.metric.data() + std::size_t(level.index(x + around[i].x, y + around[i].y)) * 4;
          const auto* b = level.metric.data() + std::size_t(level.index(sx + around[i].x, sy + around[i].y)) * 4;
          std::uint64_t cell_total = 0;
          for (int c = 0; c < 4; ++c) {
            const int difference = int(a[c]) - int(b[c]);
            cell_total += std::uint64_t(difference * difference);
          }
          total += cell_total * around[i].weight;
        }
        if (total < best) {
          best = total;
          best_source = source;
        }
      };
      for (std::size_t i = 0; i < sources.size(); i += stride) score(sources[i]);
      // Continuing a neighbour's source keeps structure in one piece.
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= width || ny >= level.height) continue;
          const auto offset = level.offset[std::size_t(level.index(nx, ny))];
          if (!offset.valid()) continue;
          const int sx = x + offset.x, sy = y + offset.y;
          if (usable(level, rules, x, y, offset)) score(level.index(sx, sy));
        }
      }
      if (best_source < 0) {
        chosen[item] = {};
        return;
      }
      const auto* pixel = level.metric.data() + std::size_t(best_source) * 4;
      chosen[item] = {pixel[0], pixel[1], pixel[2], pixel[3]};
      chosen_offsets[item] = Offset{
          static_cast<std::int16_t>(best_source % width - x),
          static_cast<std::int16_t>(best_source / width - y)};
    });
    for (std::size_t item = 0; item < shell.size(); ++item) {
      const auto cell = std::size_t(shell[item]);
      level.offset[cell] = chosen_offsets[item];
      std::copy_n(chosen[item].data(), 4, level.metric.data() + cell * 4);
      level.filled[cell] = 1;
    }
  }
}

}  // namespace

void write_texture_channel(Level& level, int x0, int y0, int size) {
  constexpr int kGain = 2;
  const int width = level.width, height = level.height;
  std::vector<std::uint8_t> values(std::size_t(size) * std::size_t(size));
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const int cx = x0 + x, cy = y0 + y;
      const auto* here = level.metric.data() + std::size_t(level.index(cx, cy)) * 4;
      if (here[3] < 128) {
        values[std::size_t(y) * std::size_t(size) + std::size_t(x)] = kTransparentTexture;
        continue;
      }
      // Stay inside the block: other blocks may not have been read yet.
      const int xl = cx > x0 ? cx - 1 : cx, xr = cx + 1 < x0 + size && cx + 1 < width ? cx + 1 : cx;
      const int yu = cy > y0 ? cy - 1 : cy, yd = cy + 1 < y0 + size && cy + 1 < height ? cy + 1 : cy;
      const auto luma = [&](int sx, int sy) {
        const auto* pixel = level.metric.data() + std::size_t(level.index(sx, sy)) * 4;
        return int(pixel[0]) * 2 + int(pixel[1]) * 5 + int(pixel[2]);
      };
      const int gradient = std::abs(luma(xr, cy) - luma(xl, cy)) + std::abs(luma(cx, yd) - luma(cx, yu));
      values[std::size_t(y) * std::size_t(size) + std::size_t(x)] = static_cast<std::uint8_t>(std::min(gradient * kGain / 64, 254));
    }
  }
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
      level.metric[std::size_t(level.index(x0 + x, y0 + y)) * 4 + 3] = values[std::size_t(y) * std::size_t(size) + std::size_t(x)];
}

// A source patch must be solid. Next to a picture's edge the best match is that same
// edge elsewhere, and copying it would carry transparency into the replacement. Two
// separable passes, because empty cells can make up most of a region.
void close_empty_sources(Level& level) {
  const int width = level.width, height = level.height;
  const auto cells = std::size_t(width) * std::size_t(height);
  std::vector<std::uint8_t> across(cells, 0);
  paint_stroke_parallel(std::size_t(height), cells, [&](std::size_t item) {
    const int y = int(item);
    auto* out = across.data() + std::size_t(y) * std::size_t(width);
    int filled_to = -1;
    for (int x = 0; x < width; ++x) {
      const auto cell = std::size_t(level.index(x, y));
      if (level.covered[cell] || level.metric[cell * 4 + 3] != kTransparentTexture) continue;
      const int first = std::max({x - level.patch_after, filled_to + 1, 0});
      const int last = std::min(x + level.patch_before, width - 1);
      for (int ax = first; ax <= last; ++ax) out[ax] = 1;
      filled_to = std::max(filled_to, last);
    }
  });
  paint_stroke_parallel(std::size_t(height), cells * std::size_t(level.patch_size), [&](std::size_t item) {
    const int y = int(item);
    auto* source = level.source.data() + std::size_t(y) * std::size_t(width);
    for (int from = std::max(y - level.patch_before, 0); from <= std::min(y + level.patch_after, height - 1); ++from) {
      const auto* row = across.data() + std::size_t(from) * std::size_t(width);
      for (int x = 0; x < width; ++x)
        if (row[x]) source[x] = 0;
    }
  });
}

void refresh_search_maps(Level& level) {
  const auto cells = std::size_t(level.width) * std::size_t(level.height);
  const bool first = level.source.size() != cells;
  if (first) {
    level.source.assign(cells, 1);
    level.target.assign(cells, 0);
    level.offset.assign(cells, Offset{});
    level.cost.assign(cells, std::numeric_limits<std::uint32_t>::max());
    level.filled.assign(cells, 0);
  }
  // Every fresh cell closes the anchors whose patch would contain it. A cell lies in
  // the patches of anchors from cell - level.patch_after to cell + level.patch_before.
  const auto mark = [&](int x, int y) {
    const int ax0 = std::max(x - level.patch_after, 0), ax1 = std::min(x + level.patch_before, level.width - 1);
    const int ay0 = std::max(y - level.patch_after, 0), ay1 = std::min(y + level.patch_before, level.height - 1);
    for (int ay = ay0; ay <= ay1; ++ay) {
      const auto row = std::size_t(level.index(ax0, ay));
      const auto count = std::size_t(ax1 - ax0 + 1);
      std::memset(level.source.data() + row, 0, count);
      std::memset(level.target.data() + row, 1, count);
    }
  };
  if (first) {
    // A dense stroke would write each anchor up to 64 times. An uncovered anchor that
    // touches the stroke always has an outline cell inside its patch, so only outline
    // cells mark their surroundings and inner cells mark themselves.
    for (int y = level.y0; y <= level.y1; ++y) {
      for (int x = level.x0; x <= level.x1; ++x) {
        const auto cell = std::size_t(level.index(x, y));
        if (!level.covered[cell]) continue;
        const bool inner = x > 0 && y > 0 && x + 1 < level.width && y + 1 < level.height &&
            level.covered[cell - 1] && level.covered[cell + 1] &&
            level.covered[cell - std::size_t(level.width)] && level.covered[cell + std::size_t(level.width)];
        if (inner) {
          level.source[cell] = 0;
          level.target[cell] = 1;
        } else {
          mark(x, y);
        }
      }
    }
    level.fresh.clear();
  } else {
    for (const auto cell : level.fresh) mark(cell % level.width, cell / level.width);
    level.fresh.clear();
  }
  if (!level.empty_sources_closed) {
    close_empty_sources(level);
    level.empty_sources_closed = true;
  }
}

void hide_sources(Level& level, std::uint32_t variation, int block_cells) {
  if (variation == 0) return;
  const int block = std::max(block_cells, 2);
  paint_stroke_parallel(std::size_t(level.height), std::size_t(level.width) * std::size_t(level.height), [&](std::size_t row) {
    const int y = int(row);
    for (int x = 0; x < level.width; ++x) {
      const auto hash = mix((std::uint64_t(std::uint32_t(x / block)) << 32) ^ std::uint32_t(y / block) ^
                            (std::uint64_t(variation) * 0x9E3779B97F4A7C15ULL));
      if (hash & 1) level.source[std::size_t(level.index(x, y))] = 0;
    }
  });
}

void seed_offsets(Level& level, const Level* parent, const MatchRules& rules) {
  const auto rows = std::size_t(std::max(level.y1 - level.y0 + 1 + level.patch_size, 0));
  const int first_row = std::max(level.y0 - level.patch_after, 0);
  const int last_row = std::min(level.y1 + level.patch_after, level.height - 1);
  const int first_column = std::max(level.x0 - level.patch_after, 0);
  const int last_column = std::min(level.x1 + level.patch_after, level.width - 1);
  paint_stroke_parallel(rows, rows * std::size_t(std::max(last_column - first_column + 1, 0)), [&](std::size_t item) {
    const int y = first_row + int(item);
    if (y > last_row) return;
    Random random{mix(rules.seed ^ (std::uint64_t(std::uint32_t(y)) << 20) ^ 0x51ULL) | 1};
    for (int x = first_column; x <= last_column; ++x) {
      const auto cell = std::size_t(level.index(x, y));
      if (!level.target[cell]) continue;
      if (level.offset[cell].valid() && usable(level, rules, x, y, level.offset[cell])) continue;
      level.offset[cell] = Offset{};
      level.cost[cell] = std::numeric_limits<std::uint32_t>::max();
      // The coarser scale's choice, doubled.
      if (parent && parent->offset.size() == std::size_t(parent->width) * std::size_t(parent->height)) {
        const int px = std::clamp(x / 2, 0, parent->width - 1), py = std::clamp(y / 2, 0, parent->height - 1);
        const auto chosen = parent->offset[std::size_t(parent->index(px, py))];
        if (chosen.valid()) {
          const Offset doubled{static_cast<std::int16_t>(chosen.x * 2), static_cast<std::int16_t>(chosen.y * 2)};
          if (usable(level, rules, x, y, doubled)) {
            level.offset[cell] = doubled;
            continue;
          }
        }
      }
      // Otherwise any source: first close by, then anywhere reachable.
      const int widest = rules.reach > 0 ? rules.reach : std::max(level.width, level.height);
      for (int attempt = 0; attempt < 64; ++attempt) {
        const int radius = attempt < 32 ? std::min(widest, rules.radius) : widest;
        const Offset candidate{static_cast<std::int16_t>(random.around(radius)), static_cast<std::int16_t>(random.around(radius))};
        if (usable(level, rules, x, y, candidate)) {
          level.offset[cell] = candidate;
          break;
        }
      }
    }
  });
}

void refresh_costs(Level& level, const MatchRules& rules) {
  const int span = std::max(rules.distance_span, 1);
  const auto stride = std::ptrdiff_t(level.width) * 4;
  const int first_row = std::max(level.y0 - level.patch_after, 0), last_row = std::min(level.y1 + level.patch_after, level.height - 1);
  const int first_column = std::max(level.x0 - level.patch_after, 0), last_column = std::min(level.x1 + level.patch_after, level.width - 1);
  if (first_row > last_row) return;
  const auto rows = std::size_t(last_row - first_row + 1);
  paint_stroke_parallel(rows, rows * std::size_t(last_column - first_column + 1) * 8, [&](std::size_t item) {
    const int y = first_row + int(item);
    for (int x = first_column; x <= last_column; ++x) {
      const auto cell = std::size_t(level.index(x, y));
      if (!level.target[cell]) continue;
      const auto offset = level.offset[cell];
      if (!offset.valid() || !level.can_anchor(x, y)) {
        level.cost[cell] = std::numeric_limits<std::uint32_t>::max();
        continue;
      }
      const auto raw = patch_cost(patch_origin(level, x, y), patch_origin(level, x + offset.x, y + offset.y), stride, level.patch_size,
                                  std::numeric_limits<std::uint32_t>::max());
      level.cost[cell] = with_distance(raw, offset, span);
    }
  });
}

void match_pass(Level& level, const MatchRules& rules, int pass) {
  const int span = std::max(rules.distance_span, 1);
  const auto stride = std::ptrdiff_t(level.width) * 4;
  const bool forward = (pass & 1) == 0;
  const int step = forward ? 1 : -1;
  const std::size_t work = level.covered_cells * 16;
  for_blocks_checkered(level, work, [&](int block, int bx0, int by0, int bx1, int by1) {
    Random random{mix(rules.seed ^ (std::uint64_t(std::uint32_t(block)) << 24) ^ (std::uint64_t(std::uint32_t(pass)) << 8) ^
                      std::uint64_t(std::uint32_t(level.shift))) | 1};
    const int first_x = forward ? bx0 : bx1, last_x = forward ? bx1 : bx0;
    const int first_y = forward ? by0 : by1, last_y = forward ? by1 : by0;
    for (int y = first_y; forward ? y <= last_y : y >= last_y; y += step) {
      for (int x = first_x; forward ? x <= last_x : x >= last_x; x += step) {
        const auto cell = std::size_t(level.index(x, y));
        if (!level.target[cell] || !level.can_anchor(x, y)) continue;
        auto best = level.offset[cell];
        auto best_cost = level.cost[cell];
        const auto* here = patch_origin(level, x, y);
        const auto consider = [&](Offset candidate, std::uint32_t bias) {
          if (!candidate.valid() || candidate == best || !usable(level, rules, x, y, candidate)) return;
          const auto bar = static_cast<std::uint32_t>((static_cast<std::uint64_t>(best_cost) * bias) >> 10);
          const auto raw = patch_cost(here, patch_origin(level, x + candidate.x, y + candidate.y), stride, level.patch_size, bar);
          if (raw >= bar) return;
          const auto cost = with_distance(raw, candidate, span);
          if (cost < bar) {
            best = candidate;
            best_cost = cost;
          }
        };
        // Propagation: a neighbour's offset continues the same source.
        const int nx = x - step, ny = y - step;
        if (nx >= 0 && nx < level.width) consider(level.offset[std::size_t(level.index(nx, y))], 1024);
        if (ny >= 0 && ny < level.height) consider(level.offset[std::size_t(level.index(x, ny))], 1024);
        // Random search around the best so far, ever closer.
        for (int radius = rules.radius; radius >= 1; radius /= 2) {
          const int base_x = best.valid() ? best.x : 0, base_y = best.valid() ? best.y : 0;
          const int cx = std::clamp(base_x + random.around(radius), -32000, 32000);
          const int cy = std::clamp(base_y + random.around(radius), -32000, 32000);
          consider(Offset{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy)}, rules.random_bias);
        }
        level.offset[cell] = best;
        level.cost[cell] = best_cost;
      }
    }
  });
}

void vote_metric(Level& level) {
  if (level.x0 > level.x1) return;
  const int width = level.width;
  // Averaging overlapping matches softens the estimate, and a soft estimate then matches
  // only soft sources, which never recovers detail. So each cell takes the pixel of its
  // single best match: the search keeps comparing against real texture. An anchor whose
  // patch centre lies on the cell counts for more than one that merely touches it.
  std::array<std::uint32_t, kMaximumPatchSize> centre_bias{};
  for (int i = 0; i < level.patch_size; ++i) {
    const double from_centre = std::abs(double(i) - double(level.patch_size - 1) / 2.0);
    centre_bias[std::size_t(i)] = 1024 + static_cast<std::uint32_t>(std::ceil(std::max(from_centre - .5, 0.0)) * 190.0);
  }
  // Below this a cost is noise, not evidence. Without the floor, smooth regions always
  // look like the cheapest match and flood across textured ones.
  static constexpr std::uint64_t kCostFloor = 8000;
  // Sources are never covered, so reads and writes of `metric` here cannot overlap.
  const auto rows = std::size_t(level.y1 - level.y0 + 1);
  paint_stroke_parallel(rows, level.covered_cells * 32, [&](std::size_t item) {
    const int y = level.y0 + int(item);
    for (int x = level.x0; x <= level.x1; ++x) {
      if (!level.covered[std::size_t(level.index(x, y))]) continue;
      std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
      const std::uint8_t* chosen = nullptr;
      for (int dy = 0; dy < level.patch_size; ++dy) {
        const int ay = y - level.patch_after + dy;
        if (ay < 0 || ay >= level.height) continue;
        for (int dx = 0; dx < level.patch_size; ++dx) {
          const int ax = x - level.patch_after + dx;
          if (ax < 0 || ax >= width) continue;
          const auto anchor = std::size_t(ay * width + ax);
          const auto offset = level.offset[anchor];
          if (!offset.valid()) continue;
          const auto score = (std::uint64_t(level.cost[anchor]) + kCostFloor) * centre_bias[std::size_t(dx)] * centre_bias[std::size_t(dy)];
          if (score >= best) continue;
          best = score;
          chosen = level.metric.data() + std::size_t((y + offset.y) * width + (x + offset.x)) * 4;
        }
      }
      if (chosen) std::copy_n(chosen, 4, level.metric.data() + std::size_t(y * width + x) * 4);
    }
  });
}

void estimate_fresh(Level& level, const Level* parent, const MatchRules& rules) {
  if (level.x0 > level.x1) return;
  const int width = level.width;
  if (parent) {
    const auto rows = std::size_t(level.y1 - level.y0 + 1);
    paint_stroke_parallel(rows, level.covered_cells, [&](std::size_t item) {
      const int y = level.y0 + int(item);
      for (int x = level.x0; x <= level.x1; ++x) {
        const auto cell = std::size_t(y * width + x);
        if (!level.covered[cell] || level.filled[cell]) continue;
        const auto* from = parent->metric.data() + std::size_t(parent->index(std::min(x / 2, parent->width - 1), std::min(y / 2, parent->height - 1))) * 4;
        std::copy_n(from, 4, level.metric.data() + cell * 4);
        level.filled[cell] = 1;
      }
    });
    return;
  }
  peel_inward(level, rules);
}

}  // namespace vecto::core::paint_heal
