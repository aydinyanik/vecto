#include "vecto/core/paint_layer_stroke.hpp"
#include "vecto/core/paint_alpha_protect.hpp"
#include "vecto/core/work_pool.hpp"
#include "paint_stroke_parallel.hpp"
#include "paint_dab_setup.hpp"
#include "paint_simd.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "vecto/core/brush_grain.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {

// Coverage at which a pixel can no longer visibly change under the stroke cap.
constexpr float kSaturated = .9999F;

}  // namespace

// Strokes run on their own lanes: a background stroke batch must never make the
// renderer's per-frame work queue behind it on the shared geometry pool.
void paint_stroke_parallel(std::size_t count, std::size_t work, const std::function<void(std::size_t)>& task) {
  // Painting runs on the UI thread, not a playback worker: the shared pool always fans out.
  parallel_work(count, work, task);
}

PaintLayerStroke::PaintLayerStroke(PaintTileMap base, PaintPixelFormat format, PaintStrokeSettings settings)
    : base_(std::move(base)), published_(base_), format_(format), settings_(settings) {
  // Ink alpha scales painting and erasing; effect strength ignores the ink.
  const bool ink = settings_.mode == PaintStrokeMode::paint || settings_.mode == PaintStrokeMode::erase;
  const float alpha = ink ? std::clamp(settings_.color[3], 0.F, 1.F) : 1.F;
  settings_.opacity = std::clamp(settings_.opacity, 0.0, 1.0) * alpha;
  // Erasing, sharpening and tonal edits never change transparent pixels, unless
  // sharpening samples a backdrop.
  creates_tiles_ = settings_.mode == PaintStrokeMode::paint || settings_.mode == PaintStrokeMode::blur ||
      settings_.mode == PaintStrokeMode::smudge || settings_.mode == PaintStrokeMode::clone ||
      settings_.mode == PaintStrokeMode::liquify || settings_.mode == PaintStrokeMode::heal ||
      (settings_.mode == PaintStrokeMode::sharpen && settings_.backdrop);
  source_ = {std::max(settings_.color[0], 0.F), std::max(settings_.color[1], 0.F),
             std::max(settings_.color[2], 0.F), 1.F};
}

PaintLayerStroke::Work* PaintLayerStroke::work(const PaintTileKey& key) {
  if (auto found = work_.find(key); found != work_.end()) return &found->second;
  const auto base = base_.find(key);
  if (base == base_.end() && base_.size() + new_tiles_ >= kMaximumPaintTiles) return nullptr;
  Work value;
  if (base != base_.end()) value.base = base->second;
  auto* added = &work_.emplace(key, std::move(value)).first->second;
  if (base == base_.end()) ++new_tiles_;
  return added;
}

void PaintLayerStroke::allocate(Work& tile) const {
  if (tile.result) return;
  tile.result = tile.base ? *tile.base : PaintTile(format_);
  tile.mask.assign(kPaintTilePixels, 0.F);
  if (paint_stroke_feedback(settings_)) {
    tile.working.assign(kPaintTilePixels * 4, 0);
    tile.touched.assign(kPaintTilePixels, 0);
    if (tile.base)
      for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
        if (tile.base->transparent(i)) continue;
        const auto p = tile.base->pixel(i);
        for (std::size_t c = 0; c < 4; ++c)
          tile.working[i * 4 + c] = static_cast<std::uint16_t>(std::clamp(p[c], 0.F, 1.F) * 65535.F + .5F);
      }
  }
  if (settings_.dab_colors) tile.color.assign(kPaintTilePixels * 3, 0.F);
  if (settings_.retain_tail) {
    tile.settled.assign(kPaintTilePixels, 0.F);
    if (settings_.dab_colors) tile.settled_color.assign(kPaintTilePixels * 3, 0.F);
  }
}

void PaintLayerStroke::dab(const PaintDab& dab) {
  ++live_dabs_;
  if (paint_stroke_feedback(settings_)) feedback_dab(dab);
  else render(dab, Target::live);
  pool_dab(dab);
}

void PaintLayerStroke::settle(const PaintDab& dab) {
  if (!settings_.retain_tail) return;
  ++settled_dabs_;
  render(dab, Target::settled);
  pool_dab(dab);
}

void PaintLayerStroke::rewind_tail() {
  if (!settings_.retain_tail) return;
  std::vector<Work*> tiles;
  for (auto& [key, tile] : work_)
    if (tile.live_sequence > settled_dabs_ || tile.provisional) tiles.push_back(&tile);
  // Only the region live dabs touched since the last rewind differs from the
  // settled state, so a live end taper redrawn every update stays cheap.
  paint_stroke_parallel(tiles.size(), tiles.size() * kPaintTilePixels, [&](std::size_t index) {
    auto& tile = *tiles[index];
    const auto [x0, y0, x1, y1] = tile.since_rewind;
    if (x0 <= x1 && !tile.mask.empty()) {
      const bool colored = !tile.color.empty() && !tile.settled_color.empty();
      const bool owned = !tile.owner.empty() && !tile.settled_owner.empty();
      const auto* base8 = tile.base && format_ == PaintPixelFormat::rgba8 ? tile.base->bytes().data() : nullptr;
      for (int y = y0; y <= y1; ++y) {
        const auto row = std::size_t(y) * kPaintTileSize;
        const auto first = row + std::size_t(x0), count = std::size_t(x1 - x0 + 1);
        std::copy_n(tile.settled.begin() + std::ptrdiff_t(first), count, tile.mask.begin() + std::ptrdiff_t(first));
        if (colored)
          std::copy_n(tile.settled_color.begin() + std::ptrdiff_t(first * 3), count * 3, tile.color.begin() + std::ptrdiff_t(first * 3));
        if (owned)
          std::copy_n(tile.settled_owner.begin() + std::ptrdiff_t(first), count, tile.owner.begin() + std::ptrdiff_t(first));
        else if (!tile.owner.empty())
          std::fill_n(tile.owner.begin() + std::ptrdiff_t(first), count, 0U);
        if (!tile.owner_prev.empty() && !tile.settled_owner_prev.empty())
          std::copy_n(tile.settled_owner_prev.begin() + std::ptrdiff_t(first), count, tile.owner_prev.begin() + std::ptrdiff_t(first));
        else if (!tile.owner_prev.empty())
          std::fill_n(tile.owner_prev.begin() + std::ptrdiff_t(first), count, 0U);
        for (const auto& [settled, live] : {std::pair{&tile.settled_under, &tile.under}, std::pair{&tile.settled_reach, &tile.reach}}) {
          if (live->empty()) continue;
          if (settled->empty()) std::fill_n(live->begin() + std::ptrdiff_t(first), count, 0.F);
          else std::copy_n(settled->begin() + std::ptrdiff_t(first), count, live->begin() + std::ptrdiff_t(first));
        }
        if (!tile.shade.empty()) std::fill_n(tile.shade.begin() + std::ptrdiff_t(first), count, -1.F);
        // Composition skips uncovered pixels, so restart from the pre-stroke pixels.
        for (auto pixel = first; pixel < first + count; ++pixel) {
          if (format_ == PaintPixelFormat::rgba8)
            tile.result->set_rgba8(pixel, base8 ? std::array<std::uint8_t, 4>{base8[pixel * 4], base8[pixel * 4 + 1],
                                                                             base8[pixel * 4 + 2], base8[pixel * 4 + 3]}
                                                : std::array<std::uint8_t, 4>{});
          else tile.result->set_pixel(pixel, tile.base ? tile.base->pixel(pixel) : PaintPixel{});
        }
      }
      tile.dirty = {std::min(tile.dirty[0], x0), std::min(tile.dirty[1], y0),
                    std::max(tile.dirty[2], x1), std::max(tile.dirty[3], y1)};
    }
    tile.since_rewind = kClean;
    tile.live_sequence = settled_dabs_;
    tile.provisional = false;
  });
  if (!tiles.empty()) changed_ = true;
}

void PaintLayerStroke::apply(const PaintStrokeOp& op) {
  switch (op.kind) {
    case PaintStrokeOp::Kind::dab: dab(op.dab); break;
    case PaintStrokeOp::Kind::settle: settle(op.dab); break;
    case PaintStrokeOp::Kind::rewind_tail: rewind_tail(); break;
    case PaintStrokeOp::Kind::secondary: secondary(op.dab); break;
    case PaintStrokeOp::Kind::provisional: provisional(op.dab); break;
    case PaintStrokeOp::Kind::artwork_length: set_artwork_length(op.length); break;
    case PaintStrokeOp::Kind::ribbon_vertex: add_ribbon_vertex(op); break;
  }
}

void PaintLayerStroke::provisional(const PaintDab& dab) {
  if (!settings_.retain_tail) return;
  render(dab, Target::provisional);
  pool_dab(dab);
}

void PaintLayerStroke::secondary(const PaintDab& dab) {
  if (settings_.texture && settings_.texture->dual) render(dab, Target::secondary);
}

void PaintLayerStroke::resolve_textures() {
  if (textures_resolved_ || !settings_.texture) return;
  // Bakes start when the brush is chosen; only a stroke that begins before they
  // finish waits here, on the worker thread.
  for (const auto& layer : settings_.texture->layers) {
    textures_.push_back({&layer, layer.source.valid() ? layer.source.get().get() : nullptr,
                         layer.aux.valid() ? layer.aux.get().get() : nullptr});
    stroke_deposits_ |= layer.deposition && !layer.dual && !layer.dab;
  }
  textures_resolved_ = true;
}

void PaintLayerStroke::render_once(const PaintDab& dab, Target target) {
  DabSetup s;
  if (!setup_dab(dab, target, s)) return;
  // GPU wet mixing rasterizes a footprint's coverage itself.
  if (target == Target::footprint && gpu_footprint(dab, s)) return;
  const bool second = target == Target::secondary;
  const auto* texture = settings_.texture.get();
  const auto* frame = s.frame;
  const auto& spans = s.spans;
  const auto x0 = s.x0, x1 = s.x1, y0 = s.y0, y1 = s.y1;
  const auto& inv = s.inv;
  const auto& box = s.box;
  const auto* tip = s.tip;
  const double radius_px = s.radius_px, a = s.a, cross = s.cross, cy = s.cy;
  const float flow = s.flow, ceiling = s.ceiling;
  const bool shaped = s.shaped, textured = s.textured, aliased = s.aliased;
  const auto* rings = s.rings;
  const auto shaped_coverage = [&s](float u, float v) { return s.shaped_coverage(u, v); };
  // Falloff in squared distance: a table avoids a sqrt and smoothstep per pixel.
  const int steps = paint_falloff_steps(radius_px);
  const float table_steps = float(steps);
  const auto& radii = paint_falloff_radii(steps);
  auto& falloff = falloff_;
  if (!shaped) falloff.resize(std::size_t(steps) + 1);
  if (!shaped) {
    if (!aliased && !rings) {
      // Radial falloff with a one-pixel antialiased rim at the dab edge. Inside
      // both the hardness core and one rim width of the edge it is exactly 1: the
      // bound keeps a safety margin, so small hard dabs evaluate only their rims.
      int solid = 0;
      const double rim = std::clamp(1.0 / std::max(radius_px, 0.5), 0.0, 1.0);
      const double core = std::clamp(dab.hardness, 0.0, 1.0);
      const double limit = std::min(core < 1.0 ? core : 1.0, 1.0 - rim * (1 + 1e-9));
      if (limit > 0) solid = std::min(steps + 1, int(limit * limit * steps * (1 - 1e-9)) + 1);
      std::fill_n(falloff.begin(), solid, flow);
      // Selects rather than early returns, which mispredict along the rim.
      for (int i = solid; i <= steps; ++i) {
        const double rho = radii[std::size_t(i)];
        const double edge = std::min(std::max((1.0 - rho) / rim, 0.0), 1.0);
        const double t = (rho - core) / (1.0 - core);
        const double curve = 1.0 - t * t * (3.0 - 2.0 * t);
        const double smooth = rho > core && core < 1.0 ? curve : 1.0;
        falloff[std::size_t(i)] = (rho >= 1.0 ? 0.F : static_cast<float>(std::min(edge, smooth))) * flow;
      }
    } else {
      for (int i = 0; i <= steps; ++i) {
        const double rho = radii[std::size_t(i)];
        falloff[i] = aliased ? (rho < 1 - .25 / std::max(radius_px, .5) ? flow : 0.F)
                             : s.ring_coverage(float(rho), float(radius_px)) * flow;
      }
    }
  }
  const bool colored = settings_.dab_colors && !second;
  const std::array<float, 3> dab_color{std::max(dab.color[0], 0.F), std::max(dab.color[1], 0.F), std::max(dab.color[2], 0.F)};
  // Provisional dabs draw live; only their bookkeeping differs.
  const bool live = target == Target::live || target == Target::provisional || target == Target::footprint;
  const auto sequence = live_dabs_;
  const std::uint32_t owner_value = frame ? frame->index + 1 : 0;
  // A pixel owned by a dab more than two diameters back along the stroke belongs
  // to an earlier pass: where a stroke crosses itself, the later pass owns the
  // pixel, so its texture lies on top. Neighbouring dabs of one pass never
  // qualify, so their owners (and cached textures) stay put.
  const double pass_gap = 4 * radius_px;
  const auto earlier_pass = [&](std::uint32_t owner) {
    return owner != 0 && owner != owner_value && owner <= frames_.size() &&
           frames_[owner - 1]->along < frame->along - pass_gap;
  };
  // Layered Glaze: a dab that covers a pixel the stroke left a tip length of
  // travel ago starts a new pass there, and the paint of the pass before goes
  // under it at the stroke's opacity. The share rises over half a tip length, so
  // the inside of a tight turn has no hard step, and a wobbling edge, which
  // leaves a pixel for a few dabs only, never counts as a second pass.
  const bool layered = settings_.layered && !second && target != Target::footprint;
  const float travel = float(dab.travel), pass_near = float(radius_px), pass_far = float(2 * radius_px);
  const float layer_opacity = float(std::clamp(settings_.opacity, 0.0, 1.0));
  // Each tile allocates its own buffers on its own lane first.
  const auto prepare = [&](std::size_t index) {
    auto* tile = spans[index].tile;
    allocate(*tile);
    if (layered)
      for (auto* buffer : {live ? &tile->under : &tile->settled_under, live ? &tile->reach : &tile->settled_reach})
        if (buffer->empty()) buffer->assign(kPaintTilePixels, 0.F);
    if (second && tile->secondary.empty()) tile->secondary.assign(kPaintTilePixels, 0.F);
    if (live && texture && texture->stroke && tile->shade.empty()) tile->shade.assign(kPaintTilePixels, -1.F);
    if (owner_value != 0 && texture && texture->owner) {
      for (auto* buffer : {live ? &tile->owner : &tile->settled_owner, live ? &tile->owner_prev : &tile->settled_owner_prev})
        if (buffer->empty()) buffer->assign(kPaintTilePixels, 0);
    }
  };
  // Bands of rows rather than whole tiles keep every lane busy even when a large
  // or narrow dab covers only a few tiles. Each band reports its own changed rows.
  constexpr std::int64_t kBandRows = 32;
  struct Band { std::size_t span; std::int64_t first, last; DirtyRect dirty{kClean}; bool touched{}; };
  std::vector<Band> bands;
  for (std::size_t index = 0; index < spans.size(); ++index) {
    const std::int64_t oy = std::int64_t(spans[index].key.y) * kPaintTileSize;
    const auto py0 = std::max(y0, oy), py1 = std::min(y1, oy + kPaintTileSize - 1);
    for (auto row = py0; row <= py1; row += kBandRows) bands.push_back({index, row, std::min(row + kBandRows - 1, py1)});
  }
  const auto accumulate = [&](std::size_t band_index) {
    auto& band = bands[band_index];
    const auto [key, tile] = spans[band.span];
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    const auto px0 = std::max(x0, ox), px1 = std::min(x1, ox + kPaintTileSize - 1);
    const auto py0 = band.first, py1 = band.last;
    auto& masks = second ? tile->secondary : live ? tile->mask : tile->settled;
    auto& colors = live ? tile->color : tile->settled_color;
    auto& owners = live ? tile->owner : tile->settled_owner;
    auto& previous_owners = live ? tile->owner_prev : tile->settled_owner_prev;
    const bool owned = owner_value != 0 && !owners.empty();
    auto dirty = kClean;
    bool touched_tile = false;
    // A textured row's pixels, by offset from its first pixel (see below).
    struct Lanes {
      std::array<float, kPaintTileSize> u, v, coverage, grain;
      std::array<std::uint16_t, kPaintTileSize> covered, grained;
    };
    thread_local Lanes lanes;
    for (auto py = py0; py <= py1; ++py) {
      const double dy = py + .5 - dab.y, b = cross * dy, c = cy * dy * dy;
      // The row's covered span: inside the tip's box (u and v are linear in dx)
      // or inside the unit disc.
      double low, high;
      if (tip) {
        low = -1e30; high = 1e30;
        const auto clip = [&](double slope, double offset, double minimum, double maximum) {
          if (std::abs(slope) < 1e-12) {
            if (offset < minimum || offset > maximum) { low = 1; high = 0; }
            return;
          }
          const double p = (minimum - offset) / slope, q = (maximum - offset) / slope;
          low = std::max(low, std::min(p, q));
          high = std::min(high, std::max(p, q));
        };
        clip(inv[0], inv[2] * dy, box[0], box[2]);
        clip(inv[1], inv[3] * dy, box[1], box[3]);
        if (low > high) continue;
      } else {
        const double discriminant = b * b - a * (c - 1);
        if (discriminant <= 0) continue;
        const double root = std::sqrt(discriminant);
        low = (-b - root) / a;
        high = (-b + root) / a;
      }
      const auto first = std::max<std::int64_t>(px0, std::int64_t(std::ceil(dab.x - .5 + low)));
      const auto last = std::min<std::int64_t>(px1, std::int64_t(std::floor(dab.x - .5 + high)));
      if (first > last) continue;
      const std::size_t row_offset = std::size_t(py - oy) * kPaintTileSize;
      float* row = masks.data() + row_offset;
      float* color_row = colored ? colors.data() + row_offset * 3 : nullptr;
      std::uint32_t* owner_row = owned ? owners.data() + row_offset : nullptr;
      std::uint32_t* previous_row = owned && !previous_owners.empty() ? previous_owners.data() + row_offset : nullptr;
      float* shade_row = live && owned && !tile->shade.empty() ? tile->shade.data() + row_offset : nullptr;
      float* under_row = layered ? (live ? tile->under : tile->settled_under).data() + row_offset : nullptr;
      float* reach_row = layered ? (live ? tile->reach : tile->settled_reach).data() + row_offset : nullptr;
      const float dx0 = float(first + .5 - dab.x);
      // Squared distance is quadratic in dx: step it with float differences.
      float distance = float((a * dx0 + 2.0 * b) * dx0 + c);
      float delta = float(a * (2.0 * dx0 + 1.0) + 2.0 * b);
      const float delta_step = float(2.0 * a);
      // Tip coordinates are affine in dx.
      float u = float(inv[0] * dx0 + inv[2] * dy), v = float(inv[1] * dx0 + inv[3] * dy);
      const float du = float(inv[0]), dv = float(inv[1]);
      const bool track = shaped || textured;
      bool touched = false;
      // Textured tips evaluate the row's coverage and grain in four-lane batches
      // first (paint_dab_lanes.cpp) and the loop below reads them. The pass picks
      // the pixels the loop evaluates, at the coordinates the loop steps to,
      // before the loop changes any pixel, so every value is the one it computes.
      if (textured) {
        std::size_t covers = 0, grains = 0;
        float lane_u = u, lane_v = v, lane_distance = distance, lane_delta = delta;
        for (auto px = first; px <= last; ++px) {
          const auto k = std::uint16_t(px - first);
          const std::size_t x = std::size_t(px - ox);
          const bool saturated = !color_row && !reach_row && row[x] >= kSaturated;
          lanes.u[k] = lane_u;
          lanes.v[k] = lane_v;
          if (shaped) {
            if (!saturated || (owner_row && earlier_pass(owner_row[x]))) lanes.covered[covers++] = k;
          } else {
            lanes.coverage[k] = falloff[std::size_t(std::clamp(lane_distance, 0.F, 1.F) * table_steps + .5F)];
          }
          if (!saturated) lanes.grained[grains++] = k;
          lane_u += du; lane_v += dv;
          lane_distance += lane_delta; lane_delta += delta_step;
        }
        s.shaped_coverage_lanes(lanes.u.data(), lanes.v.data(), lanes.covered.data(), covers, lanes.coverage.data());
        // Grain only where the dab covers the pixel.
        std::size_t kept = 0;
        for (std::size_t i = 0; i < grains; ++i)
          if (lanes.coverage[lanes.grained[i]] > 0.F) lanes.grained[kept++] = lanes.grained[i];
        s.tip_texture_lanes(lanes.u.data(), lanes.v.data(), lanes.grained.data(), kept, lanes.grain.data());
        // Height blend: the grain becomes the share of the coverage that rises over it.
        if (s.height > 0.F && !aliased)
          for (std::size_t i = 0; i < kept; ++i) {
            const auto k = lanes.grained[i];
            lanes.grain[k] = s.relief(lanes.coverage[k], lanes.grain[k]);
          }
      }
      // Without owners or dab colors, textured pixels only accumulate coverage.
      const bool accumulated = textured && !owner_row && !color_row && !reach_row;
      if (accumulated)
        touched = paint_accumulate_lanes(row + (first - ox), lanes.coverage.data(), lanes.grain.data(),
                                         std::size_t(last - first + 1), dab.maximum, ceiling, aliased, kSaturated);
      for (auto px = first; !accumulated && px <= last; ++px) {
        const std::size_t x = std::size_t(px - ox);
        const auto k = std::size_t(px - first);
        float& mask = row[x];
        // Overlapping dabs saturate most pixels; without dab colors they can
        // no longer change, so skip their coverage entirely. A layered stroke
        // needs every dab's coverage to tell a new pass from the same one.
        if (!color_row && !reach_row && mask >= kSaturated) {
          // Without pixel owners nothing reads a saturated run: skip a run of eight
          // or more whole and resume the stepped terms from the row formulas.
          // Tip textures and pixel art keep stepping: their thresholds would flip
          // on the resumed coordinates' rounding.
          if (!owner_row && !textured && !aliased) {
            const auto run = paint_simd::count_at_least(&mask, last - px + 1, kSaturated);
            if (run >= 8) {
              px += run - 1;
              const float dx = float(px + 1 + .5 - dab.x);
              distance = float((a * dx + 2.0 * b) * dx + c);
              delta = float(a * (2.0 * dx + 1.0) + 2.0 * b);
              u = float(inv[0] * dx + inv[2] * dy);
              v = float(inv[1] * dx + inv[3] * dy);
              continue;
            }
          }
          // A saturated pixel's coverage cannot change, but a later pass of the
          // stroke still takes it over where the dab covers it.
          if (owner_row && earlier_pass(owner_row[x]) &&
              (shaped ? (textured ? lanes.coverage[k] : shaped_coverage(u, v))
                      : falloff[std::size_t(std::clamp(distance, 0.F, 1.F) * table_steps + .5F)]) > 0.F) {
            if (previous_row) previous_row[x] = owner_row[x];
            owner_row[x] = owner_value;
            if (shade_row) shade_row[x] = -1.F;
            touched = true;  // recomposite with the new pass's texture
          }
          if (track) { u += du; v += dv; }
          if (!shaped) { distance += delta; delta += delta_step; }
          continue;
        }
        float coverage;
        if (shaped) {
          coverage = textured ? lanes.coverage[k] : shaped_coverage(u, v);
        } else {
          const float clamped = std::clamp(distance, 0.F, 1.F);
          distance += delta; delta += delta_step;
          coverage = falloff[static_cast<std::size_t>(clamped * table_steps + .5F)];
        }
        if (textured && coverage > 0.F) {
          const float grain = lanes.grain[k];
          coverage = aliased ? (grain >= .5F ? coverage : 0.F) : coverage * grain;
        }
        if (track) { u += du; v += dv; }
        if (reach_row && coverage > 0.F) {
          const float gap = travel - reach_row[x];
          if (mask > 0.F && gap > pass_near) {
            const float t = std::min((gap - pass_near) / (pass_far - pass_near), 1.F);
            const float share = t * t * (3.F - 2.F * t);
            under_row[x] += layer_opacity * mask * share * (1.F - under_row[x]);
            mask *= 1.F - share;
            // The stored color is weighted by the mask: thin it with the mask.
            if (color_row)
              for (int channel = 0; channel < 3; ++channel)
                color_row[x * 3 + std::size_t(channel)] *= 1.F - share;
            touched = true;
          }
          reach_row[x] = travel;
        }
        float next = dab.maximum ? std::max(mask, coverage) : mask + coverage * (1.F - mask);
        if (ceiling > 0.F) next = std::max(mask, std::min(next, coverage * ceiling));
        // A pixel takes the frame of the dab that first covers it substantially;
        // later dabs of the same pass take it over only while it is still weakly
        // covered, and a later pass always does. Its cached texture changes only
        // with its frame.
        if (owner_row && coverage > 0.F && (mask < .5F || earlier_pass(owner_row[x]) || owner_row[x] == 0)) {
          if (owner_row[x] != owner_value) touched = true;
          // A later pass keeps the earlier one underneath it.
          if (previous_row && mask >= .5F && earlier_pass(owner_row[x])) previous_row[x] = owner_row[x];
          owner_row[x] = owner_value;
          if (shade_row) shade_row[x] = -1.F;
        }
        // Saturated coverage still takes a colored dab's color.
        if (color_row ? coverage < 1e-6F : next - mask < 1e-6F) continue;
        const float covered = mask;
        mask = next;
        if (color_row) {
          // The stored color stays the pixel's straight color times its mask,
          // whichever way the mask grows (Glaze maximum, ceiling, layered
          // passes): the composite divides by the mask. The dab's share of the
          // straight color is its coverage over the coverage built so far.
          const float share = covered > 0.F ? coverage / (covered + coverage * (1.F - covered)) : 1.F;
          const float kept = covered > 0.F ? (1.F - share) * next / covered : 0.F;
          float* rgb = color_row + x * 3;
          for (int channel = 0; channel < 3; ++channel)
            rgb[channel] = rgb[channel] * kept + dab_color[channel] * share * next;
        }
        touched = true;
      }
      if (!touched) continue;
      touched_tile = true;
      dirty = {std::min(dirty[0], int(first - ox)), std::min(dirty[1], int(py - oy)),
               std::max(dirty[2], int(last - ox)), std::max(dirty[3], int(py - oy))};
    }
    band.dirty = dirty;
    band.touched = touched_tile;
  };
  const std::size_t area = std::size_t(x1 - x0 + 1) * std::size_t(y1 - y0 + 1);
  // Tiles that earlier dabs allocated need only buffer checks: wake no lanes.
  const bool allocated = std::all_of(spans.begin(), spans.end(), [](const DabSetup::Span& span) { return span.tile->result.has_value(); });
  paint_stroke_parallel(spans.size(), allocated ? 0 : spans.size() * kPaintTilePixels, prepare);
  // Shaped tips sample a distance field or image per pixel.
  paint_stroke_parallel(bands.size(), area * (textured ? 4 : 1) * (shaped ? 4 : 1), accumulate);
  bool touched_any = false;
  for (const auto& band : bands) {
    if (!band.touched) continue;
    auto* tile = spans[band.span].tile;
    if (target == Target::live) tile->live_sequence = sequence;
    // Settled dabs reach the live mask at the next rewind, which copies only the
    // rect since the last one. A full-size settled dab reaches past the tapered
    // preview that drew it, so its rect joins that region too.
    const bool settled = target == Target::settled;
    if (target == Target::provisional || settled) tile->provisional = true;
    if (band.dirty[0] > band.dirty[2]) continue;
    if (target == Target::footprint) {
      if (tile->footprint[0] > tile->footprint[2]) footprint_tiles_.push_back({spans[band.span].key, tile});
      auto& rect = tile->footprint;
      rect = {std::min(rect[0], band.dirty[0]), std::min(rect[1], band.dirty[1]),
              std::max(rect[2], band.dirty[2]), std::max(rect[3], band.dirty[3])};
    }
    for (auto* rect : {&tile->dirty, live || settled ? &tile->since_rewind : nullptr, live ? &tile->painted : nullptr}) {
      if (!rect) continue;
      *rect = {std::min((*rect)[0], band.dirty[0]), std::min((*rect)[1], band.dirty[1]),
               std::max((*rect)[2], band.dirty[2]), std::max((*rect)[3], band.dirty[3])};
    }
    touched_any = true;
  }
  if (touched_any) changed_ = true;
  if (target == Target::footprint && settings_.mode == PaintStrokeMode::paint) footprint_box(s);
}

// Stroke (canvas and along-stroke) texture layers at one pixel. Pixels take the
// frame of the dab that last covered them, so along-stroke coordinates continue
// across dabs and tiles; canvas layers are paper fixed to the layer.
void PaintLayerStroke::frame_coordinates(std::uint32_t owner, FrameCoordinates& cached) const {
  if (owner > frames_.size()) owner = 0;
  if (owner != cached.owner) {
    cached.owner = owner;
    const PaintTextureFrame* frame = owner ? frames_[owner - 1].get() : nullptr;
    cached.pressure = frame ? frame->pressure : .55F;
    // along = a x + b y + c and across likewise, from the frame's path point.
    std::array<double, 3> along{}, across{};
    if (frame) {
      along = {frame->tangent_x, frame->tangent_y, frame->along - frame->x * frame->tangent_x - frame->y * frame->tangent_y};
      across = {-frame->tangent_y, frame->tangent_x, frame->x * frame->tangent_y - frame->y * frame->tangent_x};
    }
    for (std::size_t c = 0; c < 3; ++c) cached.across[c] = across[c] * (frame ? frame->inverse_half_width : 0.F);
    cached.along_px = along;
    cached.across_px = across;
    for (std::size_t i = 0; i < textures_.size(); ++i) {
      const auto& layer = *textures_[i].layer;
      const auto& p = frame ? frame->layers[i] : layer.fixed;
      cached.parameters[i] = &p;
      const bool canvas = layer.space == BrushMappingSpace::canvas;
      // Movement scales along-stroke grain's along coordinate (1 elsewhere).
      const double m = layer.movement;
      const std::array<double, 3> u = canvas ? std::array<double, 3>{1, 0, 0} : std::array<double, 3>{along[0] * m, along[1] * m, along[2] * m};
      const std::array<double, 3> v = canvas ? std::array<double, 3>{0, 1, 0} : across;
      auto& coefficients = cached.layers[i];
      for (std::size_t c = 0; c < 3; ++c) {
        coefficients[c] = (u[c] * p.cosine + v[c] * p.sine) * p.inverse_tile;
        coefficients[3 + c] = (-u[c] * p.sine + v[c] * p.cosine) * p.inverse_tile;
      }
      coefficients[2] += layer.offset_s;
      coefficients[5] += layer.offset_t;
    }
  }
}

float PaintLayerStroke::stroke_texture(std::uint32_t owner, std::int64_t x, std::int64_t y, FrameCoordinates& cached,
                                       bool dual) const {
  frame_coordinates(owner, cached);
  const double px = double(x) + .5, py = double(y) + .5;
  const auto& e = cached.across;
  const float edge = float(std::abs(e[0] * px + e[1] * py + e[2]));
  float alpha = 1.F;
  for (std::size_t i = 0; i < textures_.size(); ++i) {
    const auto& t = textures_[i];
    const auto& layer = *t.layer;
    if (layer.dab || layer.dual != dual || !t.source) continue;
    const auto& p = *cached.parameters[i];
    const auto& k = cached.layers[i];
    const double s = k[0] * px + k[1] * py + k[2], r = k[3] * px + k[4] * py + k[5];
    float value = paint_texture_value(layer, *t.source, t.aux, s, r, p.level, edge, cached.pressure);
    value = layer.deposition ? brush_grain_deposition(value, p.strength, 0.F, 0.F, layer.deposition_softness)
                            : 1.F + (value - 1.F) * p.strength;
    alpha += (paint_mask_blend(alpha, value, layer.blend) - alpha) * layer.opacity;
  }
  return std::clamp(alpha, 0.F, 1.F);
}

// Composites accumulated coverage over the pre-stroke pixels once per published
// frame, only inside the region dabs changed since the previous publication.
void PaintLayerStroke::composite(const PaintTileKey& key, Work& tile, int y0, int y1) const {
  if (!tile.working.empty()) { composite_feedback(tile, y0, y1); return; }
  if (settings_.mode == PaintStrokeMode::dodge || settings_.mode == PaintStrokeMode::burn) {
    composite_tonal(key, tile, y0, y1);
    return;
  }
  if (settings_.mode == PaintStrokeMode::heal) {
    composite_heal(key, tile, y0, y1);
    return;
  }
  if (settings_.mode == PaintStrokeMode::clone) {
    if (settings_.restore_tiles) composite_restore(key, tile, y0, y1);
    else composite_clone(key, tile, y0, y1);
    return;
  }
  const int x0 = tile.dirty[0], x1 = tile.dirty[2];
  auto& result = *tile.result;
  const float cap = static_cast<float>(settings_.opacity);
  const bool erase = settings_.mode == PaintStrokeMode::erase;
  const auto* texture = settings_.texture.get();
  const bool dual = texture && texture->dual && !tile.secondary.empty();
  const bool stroke_textured = texture && texture->stroke && !textures_.empty() && !tile.shade.empty();
  const bool art = texture && texture->artwork;
  const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
  // 8-bit fast paths: painting onto transparent pixels or onto the stroke's own
  // color, and erasing, all keep the stored straight color, so only alpha needs
  // compositing and the color is never re-encoded per pixel.
  const bool bytes8 = format_ == PaintPixelFormat::rgba8;
  std::array<std::uint8_t, 4> encoded{};
  const bool colored = settings_.dab_colors && !erase;
  const bool burnt = settings_.burnt_edges > 0.F && !erase;
  if (bytes8 && !erase) encoded = PaintTile::encode_rgba8(source_, .5F);
  const std::uint8_t* under8 = bytes8 && tile.base ? tile.base->bytes().data() : nullptr;
  FrameCoordinates coordinates, previous_coordinates;
  // Art brushes: the ribbon's own coverage and colors for these rows.
  thread_local std::vector<std::array<float, 4>> ribbon;
  thread_local std::vector<std::uint32_t> ribbon_owners;
  if (art) fill_ribbon(key, tile, y0, y1, ribbon, ribbon_owners);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      const float mask = art ? ribbon[std::size_t(y - y0) * kPaintTileSize + std::size_t(x)][3] : tile.mask[index];
      if (mask <= 0.F) {
        // A re-fitted ribbon may leave pixels it covered before: restore them.
        if (art) {
          if (bytes8) tile.result->set_rgba8(index, under8 ? std::array<std::uint8_t, 4>{under8[index * 4], under8[index * 4 + 1],
                                                                                        under8[index * 4 + 2], under8[index * 4 + 3]}
                                                           : std::array<std::uint8_t, 4>{});
          else tile.result->set_pixel(index, tile.base ? tile.base->pixel(index) : PaintPixel{});
        }
        continue;
      }
      // The Dual Brush blends primary coverage with its own mask, then stroke
      // textures mask the result; both may lower coverage as the stroke grows.
      float coverage = mask;
      std::uint32_t owner = tile.owner.empty() ? 0 : tile.owner[index];
      const std::uint32_t previous = tile.owner_prev.empty() ? 0 : tile.owner_prev[index];
      if (art && !ribbon_owners.empty() && !tile.owner.empty()) {
        // The ribbon's frame here may change as it grows over itself and re-fits.
        const auto now = ribbon_owners[std::size_t(y - y0) * kPaintTileSize + std::size_t(x)];
        if (now != owner && !tile.shade.empty()) tile.shade[index] = -1.F;
        tile.owner[index] = owner = now;
      }
      // Art brushes paint the ribbon's coverage and colors.
      std::array<float, 3> art_rgb{};
      if (art) {
        const auto& p = ribbon[std::size_t(y - y0) * kPaintTileSize + std::size_t(x)];
        art_rgb = {p[0] / mask, p[1] / mask, p[2] / mask};
      }
      if (dual) {
        float secondary = tile.secondary[index];
        if (texture->dual_grain && secondary > 0.F) secondary *= stroke_texture(owner, ox + x, oy + y, coordinates, true);
        coverage += (paint_mask_blend(coverage, secondary, texture->dual_blend) - coverage) * texture->dual_strength;
      }
      if (stroke_textured) {
        float& shade = tile.shade[index];
        if (shade < 0.F) {
          shade = stroke_texture(owner, ox + x, oy + y, coordinates);
          // Crossing passes each leave their texture: the union shows both. A
          // stroke with wet edges is one wet area, where paint going back over
          // itself merges and leaves the later pass's texture only.
          if (previous != 0 && !wet_edges_) shade = 1.F - (1.F - shade) * (1.F - stroke_texture(previous, ox + x, oy + y, previous_coordinates));
        }
        // Dry deposition makes the layers' value contact, which coverage fills.
        coverage = stroke_deposits_ ? brush_grain_buildup(coverage, shade) : coverage * shade;
      }
      // Pixel art: masks keep or drop whole pixels.
      if (settings_.aliased && (dual || stroke_textured)) coverage = coverage >= .5F * mask ? mask : 0.F;
      const float selection = settings_.selection ? settings_.selection->at(ox + x, oy + y) / 255.F : 1.F;
      if (selection <= 0.F) continue;
      float layers = coverage * cap;
      // Layered Glaze: the pass on top lies over the earlier ones, which the
      // stroke's masks and textures thin as they thin the pass itself.
      if (!tile.under.empty())
        if (const float lower = tile.under[index] * std::min(coverage / mask, 1.F); lower > 0.F) layers = lower + layers * (1.F - lower);
      const WetEdge wet = wet_edges_ ? wet_edge(ox + x, oy + y) : WetEdge{};
      const float rim = wet.rim;
      const float alpha = (wet_edges_ ? wet_alpha(layers, rim) * wet.fade : layers) * selection;
      // Pigment gathered along a wet edge deepens the color there.
      const bool gathered = rim > 0.F && settings_.wet_edge_darken > 0.F;
      if (bytes8 && !colored && !art && !burnt && !gathered && !settings_.protect_alpha) {
        const std::uint8_t* below = under8 ? under8 + index * 4 : nullptr;
        const float under_alpha = below ? below[3] / 255.F : 0.F;
        const bool same_color = !below || below[3] == 0 ||
            (below[0] == encoded[0] && below[1] == encoded[1] && below[2] == encoded[2]);
        if (erase && !below) { result.set_rgba8(index, {}); continue; }
        if (erase || same_color) {
          const float out = erase ? under_alpha * (1.F - alpha) : alpha + under_alpha * (1.F - alpha);
          auto value = erase ? std::array<std::uint8_t, 4>{below[0], below[1], below[2], 0} : encoded;
          value[3] = static_cast<std::uint8_t>(std::min(out * 255.F + paint_dither(index), 255.F));
          result.set_rgba8(index, value[3] ? value : std::array<std::uint8_t, 4>{});
          continue;
        }
      }
      const PaintPixel under = tile.base ? tile.base->pixel(index) : PaintPixel{};
      PaintPixel source = source_;
      if (art && !erase) source = {art_rgb[0], art_rgb[1], art_rgb[2], 1.F};
      // Colored dabs: the coverage-weighted color divided by coverage is straight RGB.
      else if (colored)
        for (int c = 0; c < 3; ++c) source[c] = tile.color[index * 3 + std::size_t(c)] / mask;
      if (gathered) wet_color(source, rim);
      PaintPixel out{};
      if (settings_.protect_alpha) {
        // Straight color moves toward the ink by coverage at the pixel's own alpha.
        if (erase || under[3] <= 0.F) continue;
        for (int c = 0; c < 3; ++c) out[c] = under[c] + (source[c] * under[3] - under[c]) * alpha;
        out[3] = under[3];
      } else {
        for (int c = 0; c < 4; ++c)
          out[c] = erase ? under[c] * (1.F - alpha) : source[c] * alpha + under[c] * (1.F - alpha);
      }
      if (burnt && under[3] > 0.F)
        if (const float weight = brush_burnt_weight(settings_.burnt_edges, std::min(mask, 1.F)) * selection * under[3]; weight > 0.F)
          for (int c = 0; c < 3; ++c)
            out[c] += (brush_burnt_channel(under[c] / under[3], source[c], settings_.burnt_blend) * out[3] - out[c]) * weight;
      result.set_pixel(index, out);
    }
  }
}

// Spot Healing solves the whole stroke before any tile composes, because the result
// spans tiles. While the stroke paints, the solve stays within a budget, so the result
// follows the pen; finish() takes it to full resolution.
void PaintLayerStroke::prepare_heal() {
  if (settings_.mode != PaintStrokeMode::heal) return;
  // Enough for about a 90 px radius dab at full resolution, about 10 ms.
  constexpr std::size_t kLiveCells = 25'000;
  std::vector<PaintHealCoverage> changed;
  bool any = false;
  for (auto& [key, tile] : work_) {
    if (tile.mask.empty()) continue;
    const auto& rect = tile.dirty;
    changed.push_back({key, tile.mask.data(), {rect[0], rect[1], rect[2], rect[3]}});
    any = any || rect[0] <= rect[2];
    tile.healed = {std::min(tile.healed[0], rect[0]), std::min(tile.healed[1], rect[1]),
                   std::max(tile.healed[2], rect[2]), std::max(tile.healed[3], rect[3])};
  }
  if (changed.empty() || (!any && !(finishing_ && heal_scale_ != 0))) return;
  if (!heal_) {
    heal_ = std::make_unique<PaintHealSolver>(settings_.heal, [this](std::int64_t x0, std::int64_t y, std::int64_t count, float* rgba) {
      read_row(x0, y, count, rgba);
    });
  }
  heal_->update(changed);
  heal_scale_ = heal_->solve(finishing_ ? 0 : kLiveCells, cancel_);
  heal_no_sources_ = heal_scale_ < 0 && !heal_->has_sources();
  // The whole result can change with any solve.
  for (auto& [key, tile] : work_) {
    if (tile.mask.empty()) continue;
    tile.dirty = tile.healed;
  }
}

const PaintTileMap& PaintLayerStroke::publish() {
  prepare_wet_edges();
  prepare_heal();
  std::vector<std::pair<const PaintTileKey*, Work*>> dirty;
  for (auto& [key, tile] : work_)
    if (tile.dirty[0] <= tile.dirty[2]) dirty.push_back({&key, &tile});
  (void)publish_gpu(dirty);
  // GPU tiles that could not be shown yet stay dirty for the next publication.
  if (deferred_) std::erase_if(dirty, [&](const auto& entry) { return gpu_resident(*entry.first, *entry.second); });
  // Composition runs in bands of rows rather than whole tiles, so one large
  // dab's tiles spread evenly over the lanes.
  constexpr int kBandRows = 32;
  struct Band { std::size_t tile; int first, last; };
  std::vector<Band> bands;
  std::size_t area = 0;
  for (std::size_t index = 0; index < dirty.size(); ++index) {
    const auto& rect = dirty[index].second->dirty;
    for (int row = rect[1]; row <= rect[3]; row += kBandRows)
      bands.push_back({index, row, std::min(row + kBandRows - 1, rect[3])});
    area += std::size_t(rect[2] - rect[0] + 1) * std::size_t(rect[3] - rect[1] + 1);
  }
  // The GPU composited its tiles itself.
  std::erase_if(bands, [&](const Band& band) { return gpu_resident(*dirty[band.tile].first, *dirty[band.tile].second); });
  resolve_textures();
  paint_stroke_parallel(bands.size(), area, [&](std::size_t index) {
    const auto& band = bands[index];
    composite(*dirty[band.tile].first, *dirty[band.tile].second, band.first, band.last);
  });
  std::vector<std::shared_ptr<const PaintTile>> fresh(dirty.size());
  paint_stroke_parallel(dirty.size(), dirty.size() * kPaintTilePixels, [&](std::size_t index) {
    auto& tile = *dirty[index].second;
    // Every mode, and pixels the GPU read back, keep their pre-stroke alpha.
    if (settings_.protect_alpha) protect_paint_alpha(tile.base.get(), *tile.result, tile.dirty);
    PaintTile published = *tile.result;
    const auto previous = published_.find(*dirty[index].first);
    published.stamp_revision(previous != published_.end() ? previous->second->revision().id : 0, tile.dirty,
                             std::exchange(tile.gpu_pixels, {}));
    fresh[index] = std::make_shared<const PaintTile>(std::move(published));
    tile.dirty = kClean;
  });
  for (std::size_t index = 0; index < dirty.size(); ++index) published_[*dirty[index].first] = std::move(fresh[index]);
  return published_;
}

const PaintTileMap& PaintLayerStroke::finish() {
  // Pixels the canvas showed from the GPU are read back now, once.
  finishing_ = true;
  for (auto& [key, tile] : work_) {
    tile.dirty = {std::min(tile.dirty[0], tile.shown[0]), std::min(tile.dirty[1], tile.shown[1]),
                  std::max(tile.dirty[2], tile.shown[2]), std::max(tile.dirty[3], tile.shown[3])};
    tile.shown = kClean;
  }
  (void)publish();
  for (const auto& [key, tile] : work_)
    if (published_.contains(key) && published_[key]->empty()) published_.erase(key);
  return published_;
}

}  // namespace vecto::core
