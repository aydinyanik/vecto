#include "paint_blur_field.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace vecto::core {

using paint_blur::floor_div;

namespace {

std::uint64_t pool_key(std::int64_t x, std::int64_t y) noexcept {
  return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) | static_cast<std::uint32_t>(y);
}

// Smooth value noise in 0..1 on an integer lattice.
float lattice(std::int64_t x, std::int64_t y) noexcept {
  std::uint64_t h = pool_key(x, y) * 0x9E3779B97F4A7C15ULL;
  h ^= h >> 29;
  h *= 0xBF58476D1CE4E5B9ULL;
  h ^= h >> 32;
  return static_cast<float>(h & 0xFFFFFF) / 16777215.F;
}

float value_noise(double x, double y) noexcept {
  const double fx = std::floor(x), fy = std::floor(y);
  const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy);
  float tx = static_cast<float>(x - fx), ty = static_cast<float>(y - fy);
  tx = tx * tx * (3.F - 2.F * tx);
  ty = ty * ty * (3.F - 2.F * ty);
  const float top = std::lerp(lattice(ix, iy), lattice(ix + 1, iy), tx);
  const float bottom = std::lerp(lattice(ix, iy + 1), lattice(ix + 1, iy + 1), tx);
  return std::lerp(top, bottom, ty);
}

}  // namespace

// Records a dab for wet edges: its coverage, and for wet edge variation how
// much paint it left to gather.
void PaintLayerStroke::pool_dab(const PaintDab& dab) {
  if (settings_.mode != PaintStrokeMode::paint || settings_.wet_edge_width <= 0) return;
  // The first dab's coverage is what the stroke's wet area is measured against.
  // It stays fixed: a reference that later dabs changed would differ between
  // pixels composited before and after them.
  if (wet_reference_ <= 0.F) wet_reference_ = static_cast<float>(std::clamp(dab.flow, .02, 1.0));
  if (settings_.wet_edge_variation <= 0.F) return;
  const double radius = std::max(std::hypot(dab.axes[0], dab.axes[1]), std::hypot(dab.axes[2], dab.axes[3]));
  if (!(radius > 0) || !std::isfinite(radius)) return;
  // The first dab sets the cell size: a sixteenth of its diameter.
  if (wet_pool_cell_ <= 0) wet_pool_cell_ = std::max(radius / 8, 2.0);
  const double cell = wet_pool_cell_;
  // Every cell the dab can touch, so each pixel it covers lies in a recorded cell.
  const auto x0 = static_cast<std::int64_t>(std::floor((dab.x - radius) / cell));
  const auto x1 = static_cast<std::int64_t>(std::floor((dab.x + radius) / cell));
  const auto y0 = static_cast<std::int64_t>(std::floor((dab.y - radius) / cell));
  const auto y1 = static_cast<std::int64_t>(std::floor((dab.y + radius) / cell));
  // Bound the work of one dab that is far larger than the first.
  if ((x1 - x0 + 1) * (y1 - y0 + 1) > 65536) return;
  const float pooling = std::clamp(dab.pooling, 0.F, 1.F);
  // The first dab to reach a cell decides it. A value that later dabs changed
  // would differ between pixels composited before and after them.
  for (auto y = y0; y <= y1; ++y)
    for (auto x = x0; x <= x1; ++x) wet_pool_.try_emplace(pool_key(x, y), pooling);
}

// The pooling around a pixel, 0..1, blended between the cells that dabs reached;
// 1 where none did.
float PaintLayerStroke::wet_pooling(std::int64_t x, std::int64_t y) const noexcept {
  if (wet_pool_.empty()) return 1.F;
  const double cx = (x + .5) / wet_pool_cell_ - .5, cy = (y + .5) / wet_pool_cell_ - .5;
  const double fx = std::floor(cx), fy = std::floor(cy);
  const auto ix = static_cast<std::int64_t>(fx), iy = static_cast<std::int64_t>(fy);
  const float tx = static_cast<float>(cx - fx), ty = static_cast<float>(cy - fy);
  float pooling = 0.F, total = 0.F;
  for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 2; ++i) {
      const auto found = wet_pool_.find(pool_key(ix + i, iy + j));
      if (found == wet_pool_.end()) continue;
      const float weight = (i ? tx : 1.F - tx) * (j ? ty : 1.F - ty);
      pooling += found->second * weight;
      total += weight;
    }
  return total > 0.F ? pooling / total : 1.F;
}

// Wet edges: pigment gathers along the boundary of the stroke as a whole, found
// from the stroke's wet area and its blurred copy. Dabs never leave rings,
// because overlapping dabs form one wet area before the blur.
void PaintLayerStroke::prepare_wet_edges() {
  wet_edges_ = settings_.mode == PaintStrokeMode::paint && settings_.wet_edge_width > 0 &&
      (settings_.wet_edge_darken > 0 || settings_.wet_edge_amount > 0) &&
      !paint_stroke_feedback(settings_) && !(settings_.texture && settings_.texture->artwork);
  if (!wet_edges_) return;
  const double sigma = settings_.wet_edge_width / 2;
  // A coverage change moves the blurred coverage within about three sigma.
  const auto reach = static_cast<std::int64_t>(std::ceil(3 * sigma)) + 1;
  std::vector<std::array<std::int64_t, 4>> changed;
  for (const auto& [key, tile] : work_)
    if (tile.dirty[0] <= tile.dirty[2]) {
      const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
      changed.push_back({ox + tile.dirty[0] - reach, oy + tile.dirty[1] - reach, ox + tile.dirty[2] + reach, oy + tile.dirty[3] + reach});
    }
  if (changed.empty()) return;
  std::array<std::int64_t, 4> bounds{std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::max(),
                                     std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()};
  for (const auto& g : changed) {
    bounds = {std::min(bounds[0], g[0]), std::min(bounds[1], g[1]), std::max(bounds[2], g[2]), std::max(bounds[3], g[3])};
    // Neighbouring stroke tiles inside the reach recomposite too, so the rim
    // never stops at a tile edge.
    for (auto ty = floor_div(g[1], kPaintTileSize); ty <= floor_div(g[3], kPaintTileSize); ++ty)
      for (auto tx = floor_div(g[0], kPaintTileSize); tx <= floor_div(g[2], kPaintTileSize); ++tx) {
        const auto found = work_.find({static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)});
        if (found == work_.end() || found->second.mask.empty()) continue;
        const std::int64_t ox = tx * kPaintTileSize, oy = ty * kPaintTileSize;
        auto& dirty = found->second.dirty;
        const int x0 = int(std::max<std::int64_t>(0, g[0] - ox)), y0 = int(std::max<std::int64_t>(0, g[1] - oy));
        const int x1 = int(std::min<std::int64_t>(kPaintTileSize - 1, g[2] - ox));
        const int y1 = int(std::min<std::int64_t>(kPaintTileSize - 1, g[3] - oy));
        dirty = {std::min(dirty[0], x0), std::min(dirty[1], y0), std::max(dirty[2], x1), std::max(dirty[3], y1)};
      }
  }
  paint_blur::blur<1>(bounds, sigma, wet_mask_, [this](std::int64_t x0, std::int64_t y, std::int64_t count, float* out) {
    std::fill_n(out, count, 0.F);
    const auto ty = floor_div(y, kPaintTileSize);
    const auto row = std::size_t(y - ty * kPaintTileSize) * kPaintTileSize;
    for (std::int64_t x = x0; x < x0 + count;) {
      const auto tx = floor_div(x, kPaintTileSize);
      const std::int64_t end = std::min(x0 + count - 1, (tx + 1) * kPaintTileSize - 1);
      const auto found = work_.find({static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)});
      if (found != work_.end() && !found->second.mask.empty()) {
        const auto first = row + std::size_t(x - tx * kPaintTileSize);
        for (std::int64_t i = 0; i <= end - x; ++i) out[x - x0 + i] = wet_coverage(found->second, first + std::size_t(i));
      }
      x = end + 1;
    }
  });
}

// The wet area of the stroke as a whole, 0..1. A Layered Glaze stroke keeps the passes it
// went back over apart from the pass on top; the paint is one wet area, so its
// passes count together and pigment gathers only along the outer boundary.
float PaintLayerStroke::wet_coverage(const Work& tile, std::size_t index) const noexcept {
  float coverage = std::min(tile.mask[index], 1.F);
  if (!tile.under.empty()) {
    const float opacity = static_cast<float>(std::clamp(settings_.opacity, 0.0, 1.0));
    const float lower = opacity > 0.F ? std::min(tile.under[index] / opacity, 1.F) : 0.F;
    coverage += lower * (1.F - coverage);
  }
  // The wet area ends where the paint thins out, wherever a soft tip or a low
  // flow puts that: between a quarter and three quarters of the first dab's coverage.
  const float wet = std::clamp((coverage / std::max(wet_reference_, .02F) - .25F) * 2.F, 0.F, 1.F);
  return wet * wet * (3.F - 2.F * wet);
}

// The stain a drying wash leaves, read from the blurred wet area, which rises
// from one half at the stroke's edge to one inside it. From the outside in: the
// paint bleeds out softly, a dark line marks where the wet area ended, and a
// soft fall-off lies behind it. A soft tip blurs to a gentle slope, so all three
// spread out; a hard tip keeps them tight.
//
// Nothing about a real stain is even. Where the stroke was fast or light, and in
// broad patches about a brush width across, less paint gathers: the line fades
// and the edge bleeds wider instead (Edge variation). Paper grain makes the edge
// wander and the line swell and thin (Edge grain); it is fixed to the layer, so
// every stroke stains the same paper.
PaintLayerStroke::WetEdge PaintLayerStroke::wet_edge(std::int64_t x, std::int64_t y) const noexcept {
  // The blur is approximate: within a hundredth of full is inside the stroke.
  const float depth = wet_mask_.at(x, y)[0] - .5F;
  if (depth >= .49F) return {};
  const double sigma = settings_.wet_edge_width / 2;
  float gathered = 1.F;
  if (settings_.wet_edge_variation > 0.F) {
    const double broad = 1.0 / std::max(8 * sigma, 16.0);
    const float patch = std::clamp((value_noise(x * broad + 7.3, y * broad - 4.1) - .25F) * 2.F, 0.F, 1.F);
    const float wetness = wet_pooling(x, y) * (.1F + .9F * patch * patch * (3.F - 2.F * patch));
    gathered = 1.F - settings_.wet_edge_variation * (1.F - wetness);
  }
  float wander = 0.F, swell = 1.F;
  if (settings_.wet_edge_grain > 0.F) {
    const double fine = 1.0 / std::max(2 * sigma, 4.0);
    wander = settings_.wet_edge_grain * .18F * value_noise(x * fine, y * fine);
    swell = 1.F + settings_.wet_edge_grain * (1.6F * value_noise(x * fine * 2.7 + 31.5, y * fine * 2.7 - 17.25) - .8F);
  }
  // Depths are shares of the blurred edge: a tenth is a quarter of the blur radius.
  const float bleed = .14F * (2.2F - 1.2F * gathered);
  const float crest = wander + bleed;
  const float in = std::clamp((depth - wander) / bleed, 0.F, 1.F);
  WetEdge edge;
  edge.fade = in * in * (3.F - 2.F * in);
  const float line_width = .2F * swell;
  float line, halo;
  if (depth <= crest) {
    // The line comes up with the paint over the inner half of the bleed.
    const float rise = std::clamp(2.F * in - 1.F, 0.F, 1.F);
    line = halo = rise * rise * (3.F - 2.F * rise);
  } else {
    const float fall = std::clamp(1.F - (depth - crest) / line_width, 0.F, 1.F);
    line = fall * fall * (3.F - 2.F * fall);
    const float glow = std::clamp(1.F - (depth - crest) / std::max(.5F - crest, 1e-3F), 0.F, 1.F);
    halo = glow * glow;
  }
  edge.rim = (.45F * halo + .55F * line) * gathered;
  // A stain too faint to show must not change how the pixel is composited.
  if (edge.rim < 1.F / 128.F) edge.rim = 0.F;
  return edge;
}

// Stroke opacity with wet edges: Pale center thins the inside, and the pigment
// gathered along the rim covers as up to four layers of the same paint would.
float PaintLayerStroke::wet_alpha(float alpha, float rim) const noexcept {
  alpha *= 1.F - settings_.wet_edge_amount * (1.F - rim);
  const float gathered = settings_.wet_edge_darken * rim;
  if (gathered <= 0.F || alpha <= 0.F || alpha >= 1.F) return alpha;
  return 1.F - std::pow(1.F - alpha, 1.F + 3.F * gathered);
}

// Denser pigment along the rim deepens the paint's own color, so the edge is
// darker than the stroke even at full opacity. White paint has no pigment to
// gather and keeps its color.
void PaintLayerStroke::wet_color(PaintPixel& source, float rim) const noexcept {
  const float gathered = settings_.wet_edge_darken * rim;
  if (gathered <= 0.F) return;
  const float lightest = std::clamp(std::min({source[0], source[1], source[2]}), 0.F, 1.F);
  const float shade = 1.F - .5F * gathered * (1.F - lightest);
  for (int c = 0; c < 3; ++c)
    source[c] = std::pow(std::max(source[c], 0.F), 1.F + 1.5F * gathered) * shade;
}

}  // namespace vecto::core
