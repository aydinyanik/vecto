#include "paint_heal_internal.hpp"
#include "paint_stroke_parallel.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core::paint_heal {
namespace {

// Added to both sides of a lighting ratio so near-black stays stable.
constexpr float kRatioFloor = .02F;
constexpr float kRatioLimit = 4.F;
// Beyond this ratio a boundary difference no longer reads as lighting.
constexpr float kLightingLimit = 1.5F;
constexpr int kRatioWindow = 2;
// How many pixels outside the stroke compare the replacement with the real picture.
constexpr int kRingPixels = 3;
constexpr std::size_t kMembraneCells = std::size_t(4) * 1024 * 1024;
// How far (relative to the pixel) a match may differ from the best one and still blend in.
constexpr float kAgreement = .25F;

[[nodiscard]] std::int64_t floor_tile(std::int64_t pixel) noexcept {
  return pixel >= 0 ? pixel / kPaintTileSize : -((-pixel + kPaintTileSize - 1) / kPaintTileSize);
}

// Reads the picture at layer pixels, remembering the last tile: votes mostly stay on one.
struct PictureReader final {
  const ColorTiles& color;
  std::int64_t last_x{std::numeric_limits<std::int64_t>::min()}, last_y{};
  const float* pixels{};

  [[nodiscard]] const float* at(std::int64_t x, std::int64_t y) noexcept {
    const auto tx = floor_tile(x), ty = floor_tile(y);
    if (tx != last_x || ty != last_y) {
      last_x = tx;
      last_y = ty;
      pixels = color.tile(tx, ty);
    }
    if (!pixels) return nullptr;
    const auto lx = std::size_t(x - tx * kPaintTileSize), ly = std::size_t(y - ty * kPaintTileSize);
    return pixels + (ly * kPaintTileSize + lx) * 4;
  }
};

// The grid the lighting correction is solved on.
struct Membrane final {
  int shift{}, x0{}, y0{}, width{}, height{};  // x0, y0: cell (0, 0) on this scale
  // Per cell: 0 not part of the solve, 1 solved, 2 given.
  std::vector<std::uint8_t> state;
  std::vector<float> value;  // 4 per cell

  [[nodiscard]] std::size_t index(int x, int y) const noexcept { return std::size_t(y) * std::size_t(width) + std::size_t(x); }
};

void relax(Membrane& grid, float screen, std::array<float, 4> rest, int sweeps) {
  const float omega = 1.6F;
  for (int sweep = 0; sweep < sweeps; ++sweep) {
    for (int colour = 0; colour < 2; ++colour) {
      paint_stroke_parallel(std::size_t(grid.height), std::size_t(grid.width) * std::size_t(grid.height), [&](std::size_t row) {
        const int y = int(row);
        for (int x = (y + colour) & 1; x < grid.width; x += 2) {
          const auto cell = grid.index(x, y);
          if (grid.state[cell] != 1) continue;
          float sum[4] = {0, 0, 0, 0};
          int count = 0;
          const auto add = [&](int sx, int sy) {
            if (sx < 0 || sy < 0 || sx >= grid.width || sy >= grid.height) return;
            const auto neighbour = grid.index(sx, sy);
            if (!grid.state[neighbour]) return;
            for (std::size_t c = 0; c < 4; ++c) sum[c] += grid.value[neighbour * 4 + c];
            ++count;
          };
          add(x - 1, y);
          add(x + 1, y);
          add(x, y - 1);
          add(x, y + 1);
          if (count == 0) continue;
          for (std::size_t c = 0; c < 4; ++c) {
            const float solved = (sum[c] + screen * rest[c]) / (float(count) + screen);
            auto& current = grid.value[cell * 4 + c];
            current += (solved - current) * omega;
          }
        }
      });
    }
  }
}

// Solves the given cells' values into the rest: coarse first, so low frequencies arrive
// right away, then a few sweeps per scale settle the detail near the stroke's edge.
void solve_membrane(Membrane& grid, float screen, std::array<float, 4> rest) {
  if (grid.width > 8 && grid.height > 8) {
    Membrane coarse;
    coarse.width = (grid.width + 1) / 2;
    coarse.height = (grid.height + 1) / 2;
    coarse.state.assign(std::size_t(coarse.width) * std::size_t(coarse.height), 0);
    coarse.value.assign(coarse.state.size() * 4, 0.F);
    std::vector<int> given(coarse.state.size(), 0);
    for (int y = 0; y < grid.height; ++y) {
      for (int x = 0; x < grid.width; ++x) {
        const auto cell = grid.index(x, y);
        if (!grid.state[cell]) continue;
        const auto parent = coarse.index(x / 2, y / 2);
        if (grid.state[cell] == 2) {
          ++given[parent];
          for (std::size_t c = 0; c < 4; ++c) coarse.value[parent * 4 + c] += grid.value[cell * 4 + c];
        }
        coarse.state[parent] = 1;
      }
    }
    for (std::size_t cell = 0; cell < given.size(); ++cell) {
      if (!given[cell]) continue;
      coarse.state[cell] = 2;
      for (std::size_t c = 0; c < 4; ++c) coarse.value[cell * 4 + c] /= float(given[cell]);
    }
    solve_membrane(coarse, screen * 4.F, rest);
    for (int y = 0; y < grid.height; ++y) {
      for (int x = 0; x < grid.width; ++x) {
        const auto cell = grid.index(x, y);
        if (grid.state[cell] != 1) continue;
        const auto parent = coarse.index(x / 2, y / 2);
        for (std::size_t c = 0; c < 4; ++c) grid.value[cell * 4 + c] = coarse.value[parent * 4 + c];
      }
    }
    relax(grid, screen, rest, 8);
    return;
  }
  for (std::size_t cell = 0; cell < grid.state.size(); ++cell)
    if (grid.state[cell] == 1)
      for (std::size_t c = 0; c < 4; ++c) grid.value[cell * 4 + c] = rest[c];
  relax(grid, screen, rest, 64);
}

// The grid's value at a full-resolution pixel: bilinear over the cells in the solve.
[[nodiscard]] std::array<float, 4> sample_membrane(const Membrane& grid, std::int64_t px, std::int64_t py, std::array<float, 4> rest) {
  const float scale = 1.F / float(1 << grid.shift);
  const float fx = (float(px) + .5F) * scale - .5F - float(grid.x0);
  const float fy = (float(py) + .5F) * scale - .5F - float(grid.y0);
  const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
  const float tx = fx - float(ix), ty = fy - float(iy);
  std::array<float, 4> sum{};
  float weights = 0;
  for (int dy = 0; dy < 2; ++dy) {
    for (int dx = 0; dx < 2; ++dx) {
      const int x = ix + dx, y = iy + dy;
      if (x < 0 || y < 0 || x >= grid.width || y >= grid.height) continue;
      const auto cell = grid.index(x, y);
      if (!grid.state[cell]) continue;
      const float weight = (dx ? tx : 1.F - tx) * (dy ? ty : 1.F - ty);
      for (std::size_t c = 0; c < 4; ++c) sum[c] += grid.value[cell * 4 + c] * weight;
      weights += weight;
    }
  }
  if (weights <= 1.0e-4F) return rest;
  for (auto& value : sum) value /= weights;
  return sum;
}

[[nodiscard]] float encode_channel(float linear) noexcept {
  const float v = std::max(linear, 0.F);
  return v <= .0031308F ? v * 12.92F : 1.055F * std::pow(v, 1.F / 2.4F) - .055F;
}

[[nodiscard]] float decode_channel(float encoded) noexcept {
  const float v = std::max(encoded, 0.F);
  return v <= .04045F ? v / 12.92F : std::pow((v + .055F) / 1.055F, 2.4F);
}

[[nodiscard]] float luminance(const std::array<float, 3>& c) noexcept { return .3F * c[0] + .59F * c[1] + .11F * c[2]; }

[[nodiscard]] std::array<float, 3> with_luminance(std::array<float, 3> color, float target) noexcept {
  const float shift = target - luminance(color);
  for (auto& channel : color) channel += shift;
  const float lum = luminance(color);
  const float low = std::min({color[0], color[1], color[2]}), high = std::max({color[0], color[1], color[2]});
  if (low < 0.F)
    for (auto& channel : color) channel = lum + (channel - lum) * lum / (lum - low);
  if (high > 1.F)
    for (auto& channel : color) channel = lum + (channel - lum) * (1.F - lum) / (high - lum);
  return color;
}

// The healed pixel `over` combined with the original `under` by the chosen blend. Both
// are premultiplied linear; the blends read as they do on encoded straight color.
void blend_modes(PaintHealBlend blend, const float* under, float* over) noexcept {
  const float alpha = over[3];
  if (alpha <= 0.F) return;
  std::array<float, 3> top{}, bottom{};
  const float under_alpha = std::max(under[3], 1.0e-4F);
  for (std::size_t c = 0; c < 3; ++c) {
    top[c] = encode_channel(over[c] / alpha);
    bottom[c] = encode_channel(under[c] / under_alpha);
  }
  std::array<float, 3> result = top;
  switch (blend) {
    case PaintHealBlend::multiply:
      for (std::size_t c = 0; c < 3; ++c) result[c] = top[c] * bottom[c];
      break;
    case PaintHealBlend::screen:
      for (std::size_t c = 0; c < 3; ++c) result[c] = 1.F - (1.F - top[c]) * (1.F - bottom[c]);
      break;
    case PaintHealBlend::darken:
      for (std::size_t c = 0; c < 3; ++c) result[c] = std::min(top[c], bottom[c]);
      break;
    case PaintHealBlend::lighten:
      for (std::size_t c = 0; c < 3; ++c) result[c] = std::max(top[c], bottom[c]);
      break;
    case PaintHealBlend::color:
      result = with_luminance(top, luminance(bottom));
      break;
    case PaintHealBlend::luminosity:
      result = with_luminance(bottom, luminance(top));
      break;
    default:
      return;
  }
  for (std::size_t c = 0; c < 3; ++c) over[c] = decode_channel(result[c]) * alpha;
}

}  // namespace

std::vector<PaintTileKey> tiles_to_read(const ComposeInput& input) {
  const Level& search = *input.search;
  const Level& full = *input.full;
  const auto tile_x0 = input.origin_x / kPaintTileSize, tile_y0 = input.origin_y / kPaintTileSize;
  const int across = full.width / kPaintTileSize, down = full.height / kPaintTileSize;
  std::vector<std::atomic<std::uint8_t>> needed(std::size_t(across) * std::size_t(down));
  const auto mark = [&](int cx0, int cy0, int cx1, int cy1) {
    const int tx0 = std::max(cx0 / kPaintTileSize, 0), ty0 = std::max(cy0 / kPaintTileSize, 0);
    const int tx1 = std::min(cx1 / kPaintTileSize, across - 1), ty1 = std::min(cy1 / kPaintTileSize, down - 1);
    for (int ty = ty0; ty <= ty1; ++ty)
      for (int tx = tx0; tx <= tx1; ++tx)
        needed[std::size_t(ty * across + tx)].store(1, std::memory_order_relaxed);
  };
  // Under the stroke and its ring: the original pixels.
  if (full.x0 <= full.x1) {
    const int reach = kRingPixels + search.patch_size;
    mark(std::max(full.x0 - reach, 0), std::max(full.y0 - reach, 0), full.x1 + reach, full.y1 + reach);
  }
  // The sources every overlapping anchor reads.
  const int first_row = std::max(search.y0 - search.patch_after, 0), last_row = std::min(search.y1 + search.patch_after, search.height - 1);
  const int first_column = std::max(search.x0 - search.patch_after, 0), last_column = std::min(search.x1 + search.patch_after, search.width - 1);
  if (first_row <= last_row) {
    const auto rows = std::size_t(last_row - first_row + 1);
    paint_stroke_parallel(rows, rows * std::size_t(last_column - first_column + 1), [&](std::size_t item) {
      const int y = first_row + int(item);
      for (int x = first_column; x <= last_column; ++x) {
        const auto cell = std::size_t(search.index(x, y));
        if (!search.target[cell]) continue;
        const auto offset = search.offset[cell];
        if (!offset.valid()) continue;
        const int shift = search.shift;
        mark(std::max((x + offset.x - search.patch_size) << shift, 0), std::max((y + offset.y - search.patch_size) << shift, 0),
             (x + offset.x + search.patch_size + 1) << shift, (y + offset.y + search.patch_size + 1) << shift);
      }
    });
  }
  std::vector<PaintTileKey> keys;
  for (int ty = 0; ty < down; ++ty)
    for (int tx = 0; tx < across; ++tx)
      if (needed[std::size_t(ty * across + tx)].load(std::memory_order_relaxed))
        keys.push_back({static_cast<std::int32_t>(tile_x0 + tx), static_cast<std::int32_t>(tile_y0 + ty)});
  return keys;
}

void compose(const ComposeInput& input, const std::function<const float*(PaintTileKey)>& coverage, HealedTiles& healed) {
  const Level& search = *input.search;
  const Level& full = *input.full;
  if (full.x0 > full.x1) return;
  const auto tile_x0 = input.origin_x / kPaintTileSize, tile_y0 = input.origin_y / kPaintTileSize;
  // Every tile holding a covered pixel or its ring.
  std::vector<PaintTileKey> keys;
  const int first_tx = std::max(full.x0 - kRingPixels, 0) / kPaintTileSize, last_tx = std::min(full.x1 + kRingPixels, full.width - 1) / kPaintTileSize;
  const int first_ty = std::max(full.y0 - kRingPixels, 0) / kPaintTileSize, last_ty = std::min(full.y1 + kRingPixels, full.height - 1) / kPaintTileSize;
  for (int ty = first_ty; ty <= last_ty; ++ty)
    for (int tx = first_tx; tx <= last_tx; ++tx)
      keys.push_back({static_cast<std::int32_t>(tile_x0 + tx), static_cast<std::int32_t>(tile_y0 + ty)});
  std::vector<std::vector<float>*> stores;
  stores.reserve(keys.size());
  for (const auto& key : keys) {
    auto& pixels = healed[key];
    if (pixels.empty()) pixels.assign(kPaintTilePixels * 4, 0.F);
    stores.push_back(&pixels);
  }
  // Which pixels lie within the ring of a covered pixel. Worked out per tile once: a long
  // stroke has a huge bounding box and most of it is nowhere near the stroke.
  const int tiles_across = last_tx - first_tx + 1;
  std::vector<std::vector<std::uint8_t>> rings(keys.size());
  paint_stroke_parallel(keys.size(), keys.size() * kPaintTilePixels / 8, [&](std::size_t item) {
    const auto& key = keys[item];
    const int ox = int(std::int64_t(key.x) * kPaintTileSize - input.origin_x);
    const int oy = int(std::int64_t(key.y) * kPaintTileSize - input.origin_y);
    auto& ring = rings[item];
    ring.assign(kPaintTilePixels, 0);
    std::array<std::uint8_t, kPaintTileSize + kRingPixels * 2> any{};
    for (int ly = 0; ly < kPaintTileSize; ++ly) {
      any.fill(0);
      bool found = false;
      for (int sy = std::max(oy + ly - kRingPixels, 0); sy <= std::min(oy + ly + kRingPixels, full.height - 1); ++sy) {
        for (int i = 0; i < int(any.size()); ++i) {
          const int sx = ox + i - kRingPixels;
          if (sx < 0 || sx >= full.width || !full.covered[std::size_t(full.index(sx, sy))]) continue;
          any[std::size_t(i)] = 1;
          found = true;
        }
      }
      if (!found) continue;
      auto* row = ring.data() + std::size_t(ly) * kPaintTileSize;
      for (int i = 0; i < int(any.size()); ++i) {
        if (!any[std::size_t(i)]) continue;
        const int from = std::max(i - kRingPixels * 2, 0), to = std::min(i, kPaintTileSize - 1);
        for (int lx = from; lx <= to; ++lx) row[lx] = 1;
      }
    }
  });
  const auto near_covered = [&](int x, int y) {
    const int tx = x / kPaintTileSize - first_tx, ty = y / kPaintTileSize - first_ty;
    if (tx < 0 || ty < 0 || tx >= tiles_across || ty > last_ty - first_ty) return false;
    const auto& ring = rings[std::size_t(ty) * std::size_t(tiles_across) + std::size_t(tx)];
    return ring[std::size_t(y % kPaintTileSize) * kPaintTileSize + std::size_t(x % kPaintTileSize)] != 0;
  };

  // The replacement before any tone correction. Where the same offset runs through the
  // neighbourhood this is an exact copy of the source; seams blend over a few pixels.
  const int shift = search.shift;
  const float cell_scale = 1.F / float(1 << shift);
  paint_stroke_parallel(keys.size(), full.covered_cells * 16, [&](std::size_t item) {
    const auto& key = keys[item];
    auto& out = *stores[item];
    PictureReader picture{*input.color};
    const int ox = int(std::int64_t(key.x) * kPaintTileSize - input.origin_x);
    const int oy = int(std::int64_t(key.y) * kPaintTileSize - input.origin_y);
    for (int ly = 0; ly < kPaintTileSize; ++ly) {
      const int y = oy + ly;
      for (int lx = 0; lx < kPaintTileSize; ++lx) {
        const int x = ox + lx;
        const bool covered = full.covered[std::size_t(full.index(x, y))] != 0;
        if (!covered && !near_covered(x, y)) continue;
        // Every overlapping match offers a pixel; the best match decides, and only offers
        // that agree with it blend in. Averaging them all would wash out texture, because
        // neighbouring matches that fit equally well can disagree completely.
        struct Offer final {
          const float* pixel;
          float weight;
        };
        std::array<Offer, 25> offers;
        std::size_t count = 0;
        const float* decided = nullptr;
        float decided_score = 0;
        const auto gather = [&](int ax, int ay, float base_weight) {
          if (ax < 0 || ay < 0 || ax >= search.width || ay >= search.height) return;
          const auto anchor = std::size_t(search.index(ax, ay));
          const auto offset = search.offset[anchor];
          if (!offset.valid() || !search.target[anchor]) return;
          const auto* pixel = picture.at(input.origin_x + x + (std::int64_t(offset.x) << shift),
                                         input.origin_y + y + (std::int64_t(offset.y) << shift));
          if (!pixel) return;
          offers[count++] = {pixel, base_weight};
          const float score = base_weight / (1.F + float(search.cost[anchor]) / 16384.F);
          if (score > decided_score) {
            decided_score = score;
            decided = pixel;
          }
        };
        if (shift == 0) {
          static constexpr std::array<float, 5> kWeights{.14F, .61F, 1.F, .61F, .14F};
          for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx)
              gather(x + dx, y + dy, kWeights[std::size_t(dx + 2)] * kWeights[std::size_t(dy + 2)]);
        } else {
          const float fx = (float(x) + .5F) * cell_scale - .5F, fy = (float(y) + .5F) * cell_scale - .5F;
          const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
          const float tx = fx - float(ix), ty = fy - float(iy);
          gather(ix, iy, (1.F - tx) * (1.F - ty));
          gather(ix + 1, iy, tx * (1.F - ty));
          gather(ix, iy + 1, (1.F - tx) * ty);
          gather(ix + 1, iy + 1, tx * ty);
        }
        float sum[4] = {0, 0, 0, 0};
        float weights = 0;
        if (decided) {
          const float floor = decided[0] + decided[1] + decided[2] + .06F;
          for (std::size_t i = 0; i < count; ++i) {
            const auto& offer = offers[i];
            if (offer.pixel == decided) {
              for (int c = 0; c < 4; ++c) sum[c] += offer.pixel[c] * offer.weight;
              weights += offer.weight;
              continue;
            }
            const float difference = std::abs(offer.pixel[0] - decided[0]) + std::abs(offer.pixel[1] - decided[1]) +
                std::abs(offer.pixel[2] - decided[2]) + std::abs(offer.pixel[3] - decided[3]);
            const float closeness = difference / (floor * kAgreement);
            if (closeness >= 1.F) continue;
            const float weight = offer.weight * (1.F - closeness) * (1.F - closeness);
            for (int c = 0; c < 4; ++c) sum[c] += offer.pixel[c] * weight;
            weights += weight;
          }
        }
        auto* written = out.data() + (std::size_t(ly) * kPaintTileSize + std::size_t(lx)) * 4;
        if (weights > 0.F) {
          for (int c = 0; c < 4; ++c) written[c] = sum[c] / weights;
        } else if (const auto* original = picture.at(input.origin_x + x, input.origin_y + y)) {
          std::copy_n(original, 4, written);
        }
      }
    }
  });

  // The lighting correction: on the ring, how the real picture relates to the replacement.
  const bool texture = input.options.type == PaintHealType::create_texture;
  int membrane_shift = 0;
  while (membrane_shift < 8 &&
         std::size_t(((full.x1 - full.x0) >> membrane_shift) + 4) * std::size_t(((full.y1 - full.y0) >> membrane_shift) + 4) > kMembraneCells)
    ++membrane_shift;
  // Create Texture replaces the tone at a scale coarse enough to leave the grain alone.
  if (texture)
    while ((8 << membrane_shift) < input.thickness / 2 && membrane_shift < 8) ++membrane_shift;
  Membrane grid;
  grid.shift = membrane_shift;
  grid.x0 = (full.x0 >> membrane_shift) - 2;
  grid.y0 = (full.y0 >> membrane_shift) - 2;
  grid.width = ((full.x1 >> membrane_shift) + 2) - grid.x0 + 1;
  grid.height = ((full.y1 >> membrane_shift) + 2) - grid.y0 + 1;
  grid.state.assign(std::size_t(grid.width) * std::size_t(grid.height), 0);
  grid.value.assign(grid.state.size() * 4, 0.F);
  std::vector<float> ring_real(grid.state.size() * 4, 0.F), ring_copy(grid.state.size() * 4, 0.F);
  std::vector<float> inner_copy(texture ? grid.state.size() * 4 : 0, 0.F);
  std::vector<int> inner_count(texture ? grid.state.size() : 0, 0);
  std::vector<std::uint8_t> has_ring(grid.state.size(), 0), has_inner(grid.state.size(), 0);

  const auto healed_at = [&](int x, int y) -> const float* {
    const PaintTileKey key{static_cast<std::int32_t>(tile_x0 + x / kPaintTileSize), static_cast<std::int32_t>(tile_y0 + y / kPaintTileSize)};
    const auto found = healed.find(key);
    if (found == healed.end()) return nullptr;
    return found->second.data() + (std::size_t(y % kPaintTileSize) * kPaintTileSize + std::size_t(x % kPaintTileSize)) * 4;
  };
  paint_stroke_parallel(std::size_t(grid.height), full.covered_cells * 4, [&](std::size_t item) {
    const int cy = int(item);
    PictureReader picture{*input.color};
    for (int cx = 0; cx < grid.width; ++cx) {
      const auto cell = grid.index(cx, cy);
      const int px0 = (grid.x0 + cx) << membrane_shift, py0 = (grid.y0 + cy) << membrane_shift;
      const int size = 1 << membrane_shift;
      for (int y = std::max(py0, 0); y < std::min(py0 + size, full.height); ++y) {
        for (int x = std::max(px0, 0); x < std::min(px0 + size, full.width); ++x) {
          const bool covered = full.covered[std::size_t(full.index(x, y))] != 0;
          if (covered) {
            has_inner[cell] = 1;
            if (texture) {
              if (const auto* copy = healed_at(x, y)) {
                for (std::size_t c = 0; c < 4; ++c) inner_copy[cell * 4 + c] += copy[c];
                ++inner_count[cell];
              }
            }
            continue;
          }
          if (!near_covered(x, y)) continue;
          const auto* real = picture.at(input.origin_x + x, input.origin_y + y);
          const auto* copy = healed_at(x, y);
          // An empty pixel says nothing about the light around the stroke.
          if (!real || !copy || real[3] < .5F) continue;
          for (std::size_t c = 0; c < 4; ++c) {
            ring_real[cell * 4 + c] += real[c];
            ring_copy[cell * 4 + c] += copy[c];
          }
          has_ring[cell] = 1;
        }
      }
    }
  });
  const auto rest = texture ? std::array<float, 4>{.5F, .5F, .5F, 1.F} : std::array<float, 4>{1.F, 1.F, 1.F, 0.F};
  // What the whole edge asks for: the median of each channel's ratio over the ring.
  std::array<float, 3> typical_ratio{1.F, 1.F, 1.F};
  if (!texture) {
    for (std::size_t c = 0; c < 3; ++c) {
      std::vector<float> ratios;
      for (std::size_t cell = 0; cell < has_ring.size(); ++cell)
        if (has_ring[cell]) ratios.push_back((ring_real[cell * 4 + c] + kRatioFloor) / (ring_copy[cell * 4 + c] + kRatioFloor));
      if (ratios.empty()) continue;
      const auto middle = ratios.begin() + std::ptrdiff_t(ratios.size() / 2);
      std::nth_element(ratios.begin(), middle, ratios.end());
      typical_ratio[c] = std::clamp(*middle, 1.F / kRatioLimit, kRatioLimit);
    }
  }
  paint_stroke_parallel(std::size_t(grid.height), grid.state.size(), [&](std::size_t item) {
    const int cy = int(item);
    for (int cx = 0; cx < grid.width; ++cx) {
      const auto cell = grid.index(cx, cy);
      if (has_ring[cell]) {
        // Ratio of sums over a window: single noisy pixels must not streak inward.
        std::array<float, 4> real{}, copy{};
        float samples = 0;
        for (int dy = -kRatioWindow; dy <= kRatioWindow; ++dy) {
          for (int dx = -kRatioWindow; dx <= kRatioWindow; ++dx) {
            const int sx = cx + dx, sy = cy + dy;
            if (sx < 0 || sy < 0 || sx >= grid.width || sy >= grid.height) continue;
            const auto other = grid.index(sx, sy);
            if (!has_ring[other]) continue;
            for (std::size_t c = 0; c < 4; ++c) {
              real[c] += ring_real[other * 4 + c];
              copy[c] += ring_copy[other * 4 + c];
            }
            samples += 1.F;
          }
        }
        const float count = std::max(float(std::size_t(1) << (membrane_shift * 2)) * samples, 1.F);
        if (texture) {
          // Tone from the surroundings.
          grid.state[cell] = 2;
          for (std::size_t c = 0; c < 4; ++c) grid.value[cell * 4 + c] = real[c] / count;
          continue;
        }
        std::array<float, 3> ratio{};
        bool lighting = true;
        for (std::size_t c = 0; c < 3; ++c) {
          ratio[c] = std::clamp((real[c] + kRatioFloor) / (copy[c] + kRatioFloor), 1.F / kRatioLimit, kRatioLimit);
          const float against = ratio[c] / typical_ratio[c];
          lighting = lighting && against >= 1.F / kLightingLimit && against <= kLightingLimit;
        }
        // Far from what the rest of the edge asks for means a different object, not
        // different light. Spreading it would tint the whole replacement, so such cells
        // leave the tone free. A difference the whole edge agrees on is corrected fully.
        if (!lighting) {
          grid.state[cell] = 1;
          continue;
        }
        grid.state[cell] = 2;
        for (std::size_t c = 0; c < 3; ++c) grid.value[cell * 4 + c] = ratio[c];
      } else if (has_inner[cell]) {
        grid.state[cell] = 1;
      }
    }
  });
  // Diffusion: how far the correction reaches, relative to the stroke's thickness. At the
  // top it reaches everywhere; lower, the replacement keeps its own tone away from the edge.
  float screen = 0.F;
  if (!texture && input.options.diffusion < kPaintHealDiffusionMaximum) {
    const int steps = kPaintHealDiffusionMaximum - 2 - std::clamp(input.options.diffusion, kPaintHealDiffusionMinimum, kPaintHealDiffusionMaximum);
    const float reach = std::max(float(input.thickness) * std::ldexp(1.F, -steps), 1.F);
    const float cells = reach / float(1 << membrane_shift);
    screen = 1.F / std::max(cells * cells, 1.0e-3F);
  }
  solve_membrane(grid, screen, rest);
  if (texture) {
    // Turn the solved tone into a ratio against the replacement's own smooth tone.
    for (std::size_t cell = 0; cell < grid.state.size(); ++cell) {
      if (!grid.state[cell]) continue;
      const float count = inner_count[cell] > 0 ? float(inner_count[cell]) : 0.F;
      for (std::size_t c = 0; c < 3; ++c) {
        const float own = count > 0.F ? inner_copy[cell * 4 + c] / count : grid.value[cell * 4 + c];
        grid.value[cell * 4 + c] = std::clamp((grid.value[cell * 4 + c] + kRatioFloor) / (own + kRatioFloor), 1.F / kRatioLimit, kRatioLimit);
      }
      grid.value[cell * 4 + 3] = 0.F;
    }
  }

  // Replacement times correction, then the blend.
  const auto plain_rest = std::array<float, 4>{1.F, 1.F, 1.F, 0.F};
  const auto blend = input.options.blend;
  paint_stroke_parallel(keys.size(), full.covered_cells * 2, [&](std::size_t item) {
    const auto& key = keys[item];
    auto& out = *stores[item];
    PictureReader picture{*input.color};
    const auto* mask = coverage(key);
    const int ox = int(std::int64_t(key.x) * kPaintTileSize - input.origin_x);
    const int oy = int(std::int64_t(key.y) * kPaintTileSize - input.origin_y);
    for (int ly = 0; ly < kPaintTileSize; ++ly) {
      for (int lx = 0; lx < kPaintTileSize; ++lx) {
        const int x = ox + lx, y = oy + ly;
        auto* pixel = out.data() + (std::size_t(ly) * kPaintTileSize + std::size_t(lx)) * 4;
        // The ring has served its purpose: only covered pixels have a replacement.
        if (!full.covered[std::size_t(full.index(x, y))]) {
          std::fill_n(pixel, 4, 0.F);
          continue;
        }
        const auto ratio = input.options.adapts_tone ? sample_membrane(grid, x, y, plain_rest) : plain_rest;
        for (std::size_t c = 0; c < 3; ++c) pixel[c] = std::max((pixel[c] + kRatioFloor) * ratio[c] - kRatioFloor, 0.F);
        const auto* original = picture.at(input.origin_x + x, input.origin_y + y);
        static constexpr std::array<float, 4> kClear{};
        const float* under = original ? original : kClear.data();
        if (input.options.keeps_shape) {
          // The replacement takes on each pixel's own alpha.
          const float own_alpha = pixel[3] > 1.0e-4F ? under[3] / pixel[3] : 0.F;
          for (std::size_t c = 0; c < 3; ++c) pixel[c] *= own_alpha;
          pixel[3] = under[3];
        }
        if (blend != PaintHealBlend::normal && blend != PaintHealBlend::replace) blend_modes(blend, under, pixel);
        if (blend == PaintHealBlend::replace && mask) {
          // Mixing two grainy pictures by the soft edge would leave a smooth band. Mix their
          // tones, and keep the grain's strength by renormalizing the mixed detail.
          const float a = paint_heal_strength(mask[std::size_t(ly) * kPaintTileSize + std::size_t(lx)]);
          if (a >= 1.F) continue;
          const float gain = 1.F / std::sqrt(a * a + (1.F - a) * (1.F - a));
          float low_under[4] = {0, 0, 0, 0}, low_over[4] = {0, 0, 0, 0};
          int samples = 0;
          for (int dy = -3; dy <= 3; dy += 3) {
            for (int dx = -3; dx <= 3; dx += 3) {
              const auto* around = picture.at(input.origin_x + x + dx, input.origin_y + y + dy);
              if (!around) continue;
              for (int c = 0; c < 4; ++c) {
                low_under[c] += around[c];
                low_over[c] += dx == 0 && dy == 0 ? pixel[c] : around[c];
              }
              ++samples;
            }
          }
          if (samples == 0) continue;
          for (int c = 0; c < 4; ++c) {
            const float lu = low_under[c] / float(samples);
            const float lo = low_over[c] / float(samples);
            const float detail = (under[c] - lu) * (1.F - a) + (pixel[c] - lo) * a;
            pixel[c] = std::max(lu + (lo - lu) * a + detail * gain, 0.F);
          }
        }
      }
    }
  });
}

}  // namespace vecto::core::paint_heal
