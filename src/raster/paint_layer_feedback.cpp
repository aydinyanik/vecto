#include "vecto/core/paint_layer_stroke.hpp"
#include "paint_blur_field.hpp"
#include "paint_layer_composite.hpp"
#include "paint_pigment.hpp"
#include "paint_srgb_transfer.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <limits>

namespace vecto::core {
namespace {

constexpr float kUnit = 1.F / 65535.F;

using paint_blur::floor_div;

using paint_transfer::srgb_decode;
using paint_transfer::srgb_encode;

paint_composite::Layer seen_layer(const PaintStrokeSettings& s) noexcept {
  return {std::clamp(s.layer_opacity, 0.F, 1.F), s.layer_blend, s.layer_blend_space};
}
PaintPixel backdrop_pixel(const PaintBackdrop::Pixels* tile, std::size_t index) noexcept {
  PaintPixel out{};
  if (tile)
    for (std::size_t c = 0; c < 4; ++c) out[c] = float((*tile)[index * 4 + c]) * kUnit;
  return out;
}

// Dodge halves a channel's distance to white per stop and Burn its distance to
// black, in perceptual (sRGB-encoded) straight color, so blacks lift and whites
// darken as artists expect. The range weights the stops by the pixel's
// lightness. Alpha is coverage and never changes.
PaintPixel tonal(const PaintPixel& p, float stops, PaintTonalRange range) noexcept {
  const float alpha = p[3];
  if (alpha <= 1e-6F || stops == 0.F) return p;
  std::array<float, 3> e{};
  for (std::size_t c = 0; c < 3; ++c) e[c] = srgb_encode(p[c] / alpha);
  const float l = std::clamp(.2126F * e[0] + .7152F * e[1] + .0722F * e[2], 0.F, 1.F);
  const float weight = range == PaintTonalRange::shadows ? (1.F - l) * (1.F - l)
      : range == PaintTonalRange::highlights ? l * l : 4.F * l * (1.F - l);
  const float keep = std::exp2(-std::abs(stops) * weight);
  PaintPixel out{0, 0, 0, alpha};
  for (std::size_t c = 0; c < 3; ++c)
    out[c] = srgb_decode(stops > 0 ? 1.F - (1.F - e[c]) * keep : e[c] * keep) * alpha;
  return out;
}

}  // namespace

std::shared_ptr<const PaintBackdrop::Pixels> PaintBackdrop::tile(PaintTileKey key) const {
  std::shared_ptr<Entry> entry;
  {
    const std::lock_guard lock(mutex_);
    auto& slot = tiles_[key];
    if (!slot) slot = std::make_shared<Entry>();
    entry = slot;
  }
  std::call_once(entry->once, [&] { entry->pixels = render_(key); });
  return entry->pixels;
}

// With a backdrop the row is what the brush sees: the layer drawn over it.
void PaintLayerStroke::read_row_once(std::int64_t x0, std::int64_t y, std::int64_t count, float* out) const {
  std::fill_n(out, std::size_t(count) * 4, 0.F);
  const auto layer = seen_layer(settings_);
  const auto ty = floor_div(y, kPaintTileSize);
  const auto row = std::size_t(y - ty * kPaintTileSize) * kPaintTileSize;
  const std::int64_t x1 = x0 + count - 1;
  for (std::int64_t x = x0; x <= x1;) {
    const auto tx = floor_div(x, kPaintTileSize);
    const std::int64_t end = std::min(x1, (tx + 1) * kPaintTileSize - 1);
    const PaintTileKey key{static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)};
    const auto found = work_.find(key);
    const std::uint16_t* working = found != work_.end() && !found->second.working.empty()
        ? found->second.working.data() : nullptr;
    const PaintTile* base = nullptr;
    if (!working) {
      if (found != work_.end()) base = found->second.base.get();
      else if (const auto b = base_.find(key); b != base_.end()) base = b->second.get();
    }
    const auto backdrop = settings_.backdrop ? settings_.backdrop->tile(key) : nullptr;
    if (!working && !base && !backdrop) { x = end + 1; continue; }
    PaintPixel own{};
    for (; x <= end; ++x) {
      const auto index = row + std::size_t(x - tx * kPaintTileSize);
      own = {};
      if (working) {
        for (std::size_t c = 0; c < 4; ++c) own[c] = float(working[index * 4 + c]) * kUnit;
      } else if (base && !base->transparent(index)) {
        own = base->pixel(index);
      }
      if (settings_.backdrop) own = paint_composite::visible(layer, own, backdrop_pixel(backdrop.get(), index));
      std::copy(own.begin(), own.end(), out + std::size_t(x - x0) * 4);
    }
  }
}

void PaintLayerStroke::read_region(std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1,
                                   std::vector<float>& out) const {
  const auto width = x1 - x0 + 1, height = y1 - y0 + 1;
  out.resize(std::size_t(width * height * 4));
  paint_stroke_parallel(std::size_t(height), std::size_t(width * height), [&](std::size_t r) {
    read_row(x0, y0 + std::int64_t(r), width, out.data() + r * std::size_t(width) * 4);
  });
}

PaintPixel PaintBlurField::at(std::int64_t x, std::int64_t y) const noexcept {
  const auto n = std::size_t(channels);
  PaintPixel out{};
  if (factor == 1) {
    const float* p = values.data() + std::size_t((y - y0) * width + (x - x0)) * n;
    for (std::size_t c = 0; c < n; ++c) out[c] = p[c];
    return out;
  }
  const double u = (double(x) + .5) / factor - .5 - double(x0), v = (double(y) + .5) / factor - .5 - double(y0);
  const auto i = std::clamp<std::int64_t>(std::int64_t(std::floor(u)), 0, width - 2);
  const auto j = std::clamp<std::int64_t>(std::int64_t(std::floor(v)), 0, height - 2);
  const float fx = std::clamp(float(u - double(i)), 0.F, 1.F), fy = std::clamp(float(v - double(j)), 0.F, 1.F);
  const float* a = values.data() + std::size_t(j * width + i) * n;
  const float* b = a + std::size_t(width) * n;
  for (std::size_t c = 0; c < n; ++c) {
    const float top = a[c] + (a[c + n] - a[c]) * fx, bottom = b[c] + (b[c + n] - b[c]) * fx;
    out[c] = top + (bottom - top) * fy;
  }
  return out;
}

void PaintLayerStroke::blur_field(const std::array<std::int64_t, 4>& rect, PaintBlurField& field) const {
  // Blur Size is two sigma.
  paint_blur::blur<4>(rect, settings_.blur_radius / 2, field,
                      [this](std::int64_t x0, std::int64_t y, std::int64_t count, float* out) { read_row(x0, y, count, out); });
}

// One feedback dab: the shared dab kernel rasterizes its coverage (tip, size,
// dynamics, tip texture, pixel-art edges), then each covered pixel moves from
// the current result toward the mode's target by coverage times strength.
// Dabs run strictly in order; only the pixels within one dab run in parallel.
void PaintLayerStroke::feedback_dab(const PaintDab& dab) {
  footprint_tiles_.clear();
  gpu_dab_.shape.reset();
  render(dab, Target::footprint);
  const auto& m = dab.axes;
  const double radius_px = std::sqrt(std::abs(m[0] * m[3] - m[1] * m[2]));
  // Strength is per brush diameter of travel, so spacing never changes the result.
  double step = .5;
  const bool continuing = previous_center_.has_value();
  const std::array<double, 2> travel{continuing ? dab.x - (*previous_center_)[0] : 0.0,
                                     continuing ? dab.y - (*previous_center_)[1] : 0.0};
  if (continuing)
    step = std::clamp(std::hypot(dab.x - (*previous_center_)[0], dab.y - (*previous_center_)[1]) /
                      std::max(2 * radius_px, 1e-6), 0.0, 1.0);
  previous_center_ = {dab.x, dab.y};
  if (footprint_tiles_.empty()) return;
  std::array<std::int64_t, 4> rect{std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::max(),
                                      std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()};
  for (const auto& [key, tile] : footprint_tiles_) {
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    rect = {std::min(rect[0], ox + tile->footprint[0]), std::min(rect[1], oy + tile->footprint[1]),
            std::max(rect[2], ox + tile->footprint[2]), std::max(rect[3], oy + tile->footprint[3])};
  }
  const auto mode = settings_.mode;
  const float strength = static_cast<float>(settings_.opacity);
  const float rate = static_cast<float>(settings_.opacity * step);
  if (settings_.backdrop) {
    // Render the backdrop tiles this dab reads (with the blur's reach) in
    // parallel up front; the reads below only find them. Rendered tiles stay.
    const auto reach = mode == PaintStrokeMode::blur || mode == PaintStrokeMode::sharpen
        ? std::int64_t(std::ceil(1.5 * settings_.blur_radius)) + 18 : 0;
    std::vector<PaintTileKey> keys;
    for (auto ty = floor_div(rect[1] - reach, kPaintTileSize); ty <= floor_div(rect[3] + reach, kPaintTileSize); ++ty)
      for (auto tx = floor_div(rect[0] - reach, kPaintTileSize); tx <= floor_div(rect[2] + reach, kPaintTileSize); ++tx)
        keys.push_back({static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)});
    paint_stroke_parallel(keys.size(), keys.size() * kPaintTilePixels,
                          [&](std::size_t i) { (void)settings_.backdrop->tile(keys[i]); });
  }
  if (mode == PaintStrokeMode::blur || mode == PaintStrokeMode::sharpen) blur_field(rect, blur_);
  // Smudge carries what the previous dab left, shifted by whole pixels so the
  // carried paint is never resampled (and softened) on the way.
  const std::array<std::int64_t, 2> center{std::llround(dab.x), std::llround(dab.y)};
  const std::int64_t shift_x = center[0] - pickup_center_[0], shift_y = center[1] - pickup_center_[1];
  const auto pickup_width = pickup_rect_[2] - pickup_rect_[0] + 1;
  const bool smudging = mode == PaintStrokeMode::smudge && picked_up_;
  // Mixing: fresh ink blended with what the brush carries. The brush picks up
  // `wet` of the canvas under it per diameter and its fresh paint runs out by
  // `dry_out` per diameter of travel.
  const bool mixing = mode == PaintStrokeMode::paint;
  if (mixing && continuing) travel_ += step;
  // Pressure mix scales the picked-up share and wetness jitter scales Wet, per dab.
  const float fresh = 1 - (1 - static_cast<float>(std::clamp(settings_.load, 0.0, 1.0) *
                                         std::pow(1 - std::clamp(settings_.dry_out, 0.0, 1.0), travel_))) * dab.mix;
  const float pickup = static_cast<float>(1 - std::pow(1 - std::clamp(settings_.wet * dab.wetness, 0.0, 1.0), step));
  const bool liquify = mode == PaintStrokeMode::liquify;
  if ((mixing || liquify || mode == PaintStrokeMode::smudge) && settings_.mix_gpu && !settings_.wrap &&
      gpu_mix_dab(dab, {rect, center, {shift_x, shift_y}, continuing, step, strength, fresh, pickup, travel}))
    return;
  // Liquify runs on the GPU only: without it the dab moves nothing.
  if (liquify) {
    if (settings_.liquify) settings_.liquify->gpu_failed = true;
    for (auto& [key, tile] : footprint_tiles_) tile->footprint = kClean;
    return;
  }
  if (mixing) read_region(rect[0], rect[1], rect[2], rect[3], canvas_);
  const auto canvas_width = rect[2] - rect[0] + 1;
  const auto canvas_at = [&](std::int64_t x, std::int64_t y) {
    return canvas_.data() + std::size_t(((y - rect[1]) * canvas_width + (x - rect[0])) * 4);
  };
  // Smear carries an image of the picked-up paint; Dull one coverage-weighted color.
  const auto carried_at = [&](std::int64_t x, std::int64_t y) -> const float* {
    const auto px = x - shift_x, py = y - shift_y;
    if (!picked_up_ || px < pickup_rect_[0] || px > pickup_rect_[2] || py < pickup_rect_[1] || py > pickup_rect_[3])
      return canvas_at(x, y);
    return pickup_.data() + std::size_t(((py - pickup_rect_[1]) * pickup_width + (px - pickup_rect_[0])) * 4);
  };
  // carried_at over columns [x0, x1] of a row inside the rect: canvas, then
  // the pickup's columns, then canvas again, each copied as one run.
  const auto carried_row = [&](std::int64_t x0, std::int64_t x1, std::int64_t y, float* out) {
    std::int64_t lo = x1 + 1, hi = x1;
    if (picked_up_ && y - shift_y >= pickup_rect_[1] && y - shift_y <= pickup_rect_[3]) {
      lo = std::max(x0, pickup_rect_[0] + shift_x);
      hi = std::min(x1, pickup_rect_[2] + shift_x);
      if (lo > hi) { lo = x1 + 1; hi = x1; }
    }
    out = std::copy_n(canvas_at(x0, y), (lo - x0) * 4, out);
    if (lo <= hi) out = std::copy_n(carried_at(lo, y), (hi - lo + 1) * 4, out);
    std::copy_n(canvas_at(hi + 1, y), (x1 - hi) * 4, out);
  };
  // Mixing does about 38 channels of spectral work per pixel: short bands give
  // every lane a share even under small brushes.
  const int band_rows = mixing ? 4 : 32;
  // Spectral pixels perform 38-channel work; use that cost when deciding to
  // fan out, including ordinary-sized brushes below the RGBA pixel threshold.
  constexpr std::size_t kPigmentWork = 38;
  struct Band { std::size_t tile; int first, last; };
  std::vector<Band> bands;
  std::size_t area = 0;
  for (std::size_t t = 0; t < footprint_tiles_.size(); ++t) {
    const auto& f = footprint_tiles_[t].second->footprint;
    for (int row = f[1]; row <= f[3]; row += band_rows) bands.push_back({t, row, std::min(row + band_rows - 1, f[3])});
    area += std::size_t(f[2] - f[0] + 1) * std::size_t(f[3] - f[1] + 1);
  }
  const auto pool_band = [&](const Band& band, paint_pigment::Average& pool, bool carried) {
    const auto& [key, tile] = footprint_tiles_[band.tile];
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    const auto& f = tile->footprint;
    // Runs of four pool in pairs, in order: add_eight is two add_four calls.
    std::array<float, 32> pixels;
    std::array<double, 8> weights{};
    bool pending = false;
    for (int y = band.first; y <= band.last; ++y)
      for (int x = f[0]; x <= f[2]; x += 4) {
        const int count = std::min(4, f[2] - x + 1);
        std::array<double, 4> run{};
        bool empty = true;
        for (int i = 0; i < count; ++i) {
          run[std::size_t(i)] = tile->mask[std::size_t(y) * kPaintTileSize + std::size_t(x + i)];
          empty = empty && run[std::size_t(i)] <= 0;
        }
        if (empty) continue;
        const auto source = [&](int i) { return carried ? carried_at(ox + x + i, oy + y) : canvas_at(ox + x + i, oy + y); };
        if (count < 4) {
          if (pending) pool.add_four(pixels.data(), weights.data());
          pending = false;
          for (int i = 0; i < count; ++i) pool.add(source(i), run[std::size_t(i)]);
          continue;
        }
        const std::size_t slot = pending ? 4 : 0;
        std::copy(run.begin(), run.end(), weights.begin() + std::ptrdiff_t(slot));
        for (int i = 0; i < 4; ++i) std::copy_n(source(i), 4, pixels.data() + (slot + std::size_t(i)) * 4);
        if (pending) pool.add_eight(pixels.data(), weights.data());
        pending = !pending;
      }
    if (pending) pool.add_four(pixels.data(), weights.data());
  };
  PaintPixel average{};
  if (mixing && settings_.mix_dull) {
    std::vector<paint_pigment::Average> pools(bands.size());
    paint_stroke_parallel(pools.size(), area * kPigmentWork, [&](std::size_t t) { pool_band(bands[t], pools[t], false); });
    paint_pigment::Average pool;
    for (const auto& partial : pools) pool.add(partial);
    average = pool.color();
    if (!picked_up_) carried_ = average;
  }
  // Smear only: Mix Blur lays down the carried paint blurred (on the coarse grid
  // large radii use), and Mix Softening blends it toward its coverage-weighted
  // average. The carried paint itself stays sharp, so blur never compounds.
  const bool blurring = mixing && !settings_.mix_dull && dab.mix_blur >= .5F;
  if (blurring)
    paint_blur::blur<4>(rect, dab.mix_blur / 2, held_blur_, [&](std::int64_t x0, std::int64_t y, std::int64_t count, float* out) {
      // Beyond the rect, its edge pixels extend.
      const auto cy = std::clamp(y, rect[1], rect[3]);
      const auto end = x0 + count;
      auto x = x0;
      for (; x < end && x < rect[0]; ++x, out += 4) std::copy_n(carried_at(rect[0], cy), 4, out);
      if (x < end && x <= rect[2]) {
        const auto last = std::min(end - 1, rect[2]);
        carried_row(x, last, cy, out);
        out += (last - x + 1) * 4;
        x = last + 1;
      }
      for (; x < end; ++x, out += 4) std::copy_n(carried_at(rect[2], cy), 4, out);
    });
  const float softening = mixing && !settings_.mix_dull ? settings_.mix_softening : 0.F;
  PaintPixel held_mean{};
  if (softening > 0) {
    std::vector<paint_pigment::Average> sums(bands.size());
    paint_stroke_parallel(sums.size(), area * kPigmentWork, [&](std::size_t t) { pool_band(bands[t], sums[t], true); });
    paint_pigment::Average total;
    for (const auto& sum : sums) total.add(sum);
    held_mean = total.color();
  }
  // Smear: the brush now holds what it held, shifted along, mixed with the
  // canvas it passed over before painting it. That reads only the canvas copy
  // and the previous pickup, so it runs in the same pass as the painting.
  const bool smearing = mixing && !settings_.mix_dull;
  const auto columns = (canvas_width + kPaintTileSize - 1) / kPaintTileSize;
  const auto pickup_rows = (rect[3] - rect[1] + band_rows) / band_rows;
  const std::size_t pickup_blocks = smearing ? std::size_t(pickup_rows * columns) : 0;
  if (smearing) next_pickup_.resize(canvas_.size());
  const auto pickup_block = [&](std::size_t b) {
    paint_pigment::Mixer paint_mix;
    const auto x0 = rect[0] + (std::int64_t(b) % columns) * kPaintTileSize;
    const auto y0 = rect[1] + (std::int64_t(b) / columns) * band_rows;
    const auto x1 = std::min(rect[2], x0 + kPaintTileSize - 1);
    const auto y1 = std::min(rect[3], y0 + band_rows - 1);
    // Runs of four pixels, two at a time; where the brush holds only the canvas
    // under it, it keeps that canvas.
    std::array<float, 32> held;
    for (auto y = y0; y <= y1; ++y)
      for (auto x = x0; x <= x1; x += 8) {
        std::array<std::int64_t, 2> counts{};
        std::array<bool, 2> unchanged{true, true};
        for (std::size_t h = 0; h < 2; ++h) {
          const auto first = x + std::int64_t(h) * 4;
          counts[h] = std::clamp<std::int64_t>(x1 - first + 1, 0, 4);
          for (std::int64_t i = 0; i < counts[h]; ++i) {
            const auto* p = carried_at(first + i, y);
            unchanged[h] = unchanged[h] && p == canvas_at(first + i, y);
            std::copy_n(p, 4, held.data() + (h * 4 + std::size_t(i)) * 4);
          }
        }
        float* out = next_pickup_.data() + (canvas_at(x, y) - canvas_.data());
        if (counts[0] == 4 && counts[1] == 4 && !unchanged[0] && !unchanged[1]) {
          paint_mix.mix_eight(held.data(), canvas_at(x, y), pickup, out);
          continue;
        }
        for (std::size_t h = 0; h < 2 && counts[h] > 0; ++h) {
          const float* run = held.data() + h * 16;
          const float* canvas = canvas_at(x + std::int64_t(h) * 4, y);
          float* run_out = out + h * 16;
          if (unchanged[h]) std::copy_n(canvas, counts[h] * 4, run_out);
          else if (counts[h] == 4) paint_mix.mix_four(run, canvas, pickup, run_out);
          else for (std::int64_t i = 0; i < counts[h]; ++i) {
            const auto paint = paint_mix.mix(run + i * 4, canvas + i * 4, pickup);
            std::copy(paint.begin(), paint.end(), run_out + i * 4);
          }
        }
      }
  };
  const auto paint_band = [&](std::size_t b) {
    std::optional<paint_pigment::Mixer> paint_mix;
    if (mixing) paint_mix.emplace();
    const auto& band = bands[b];
    const auto& [key, tile] = footprint_tiles_[band.tile];
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    const auto under = settings_.backdrop ? settings_.backdrop->tile(key) : nullptr;
    const auto layer = seen_layer(settings_);
    const auto coverage_at = [&](int x, int y) {
      const float mask = tile->mask[std::size_t(y) * kPaintTileSize + std::size_t(x)];
      return mask * (settings_.selection ? settings_.selection->at(ox + x, oy + y) / 255.F : 1.F);
    };
    // The paint for a run of up to four pixels from the first covered pixel past
    // the previous run. A full run pairs with the next one in its row, and the
    // two mix eight lanes wide (mix_eight is two mix_four calls).
    std::array<float, 32> paint_batch;
    int paint_row = -1;
    std::array<int, 2> run_first{}, run_end{};
    const auto gather = [&](int first, int count, float* destination) {
      for (int i = 0; i < count; ++i, destination += 4) {
        if (blurring) {
          const auto held = held_blur_.at(ox + first + i, oy + paint_row);
          std::copy(held.begin(), held.end(), destination);
        } else std::copy_n(settings_.mix_dull ? carried_.data() : carried_at(ox + first + i, oy + paint_row), 4, destination);
      }
    };
    const auto mix_run = [&](float* run, int count) {
      if (softening > 0) {
        if (count == 4) paint_mix->mix_four(run, held_mean.data(), softening, run, true);
        else for (int i = 0; i < count; ++i) {
          const auto paint = paint_mix->mix(run + i * 4, held_mean.data(), softening);
          std::copy(paint.begin(), paint.end(), run + i * 4);
        }
      }
      if (count == 4 && !settings_.mix_dull) paint_mix->mix_four(run, source_.data(), fresh, run, true);
      else for (int i = 0; i < count; ++i) {
        const auto paint = paint_mix->mix(run + i * 4, source_.data(), fresh);
        std::copy(paint.begin(), paint.end(), run + i * 4);
      }
    };
    const auto paint_at = [&](int x, int y) {
      if (y == paint_row && x < run_end[0]) return paint_batch.data() + (x - run_first[0]) * 4;
      if (y == paint_row && x >= run_first[1] && x < run_end[1]) return paint_batch.data() + 16 + (x - run_first[1]) * 4;
      const int last = tile->footprint[2];
      paint_row = y;
      run_first = {x, 0};
      run_end = {std::min(x + 4, last + 1), 0};
      const bool pairs = run_end[0] - x == 4 && !settings_.mix_dull;
      int next = run_end[0];
      if (pairs) while (next <= last && coverage_at(next, y) <= 0.F) ++next;
      if (pairs && next + 3 <= last) {
        run_first[1] = next;
        run_end[1] = next + 4;
        gather(x, 4, paint_batch.data());
        gather(next, 4, paint_batch.data() + 16);
        if (softening > 0) paint_mix->mix_eight(paint_batch.data(), held_mean.data(), softening, paint_batch.data(), true);
        paint_mix->mix_eight(paint_batch.data(), source_.data(), fresh, paint_batch.data(), true);
      } else {
        gather(x, run_end[0] - x, paint_batch.data());
        mix_run(paint_batch.data(), run_end[0] - x);
      }
      return paint_batch.data() + (x - run_first[0]) * 4;
    };
    for (int y = band.first; y <= band.last; ++y)
      for (int x = tile->footprint[0]; x <= tile->footprint[2]; ++x) {
        const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
        const float coverage = coverage_at(x, y);
        tile->mask[index] = 0.F;
        if (coverage <= 0.F) continue;
        std::uint16_t* stored = tile->working.data() + index * 4;
        PaintPixel current{};
        for (std::size_t c = 0; c < 4; ++c) current[c] = float(stored[c]) * kUnit;
        // Sampling modes work on what the brush sees and solve the layer back.
        const PaintPixel below = settings_.backdrop ? backdrop_pixel(under.get(), index) : PaintPixel{};
        const PaintPixel seen = settings_.backdrop ? paint_composite::visible(layer, current, below) : current;
        PaintPixel next = seen;
        const std::int64_t gx = ox + x, gy = oy + y;
        switch (mode) {
          case PaintStrokeMode::blur: {
            // One full-strength pass softens fully (about 5% of the edge left).
            const auto blurred = blur_.at(gx, gy);
            const float w = std::min(1.F, 3.F * coverage * rate);
            for (std::size_t c = 0; c < 4; ++c) next[c] += (blurred[c] - seen[c]) * w;
            break;
          }
          case PaintStrokeMode::sharpen: {
            // Toward the sharpened view of what the brush sees.
            const auto blurred = blur_.at(gx, gy);
            const float w = std::min(1.F, coverage * rate);
            for (std::size_t c = 0; c < 4; ++c) next[c] += (seen[c] - blurred[c]) * w;
            break;
          }
          case PaintStrokeMode::smudge: {
            const auto px = gx - shift_x, py = gy - shift_y;
            if (!smudging || px < pickup_rect_[0] || px > pickup_rect_[2] || py < pickup_rect_[1] || py > pickup_rect_[3]) break;
            const float* carried = pickup_.data() + std::size_t(((py - pickup_rect_[1]) * pickup_width + (px - pickup_rect_[0])) * 4);
            // How fast paint follows the brush: the share of each step it moves. That
            // share per dab is what makes the drag independent of the spacing.
            const float w = coverage * strength;
            for (std::size_t c = 0; c < 4; ++c) next[c] += (carried[c] - seen[c]) * w;
            break;
          }
          case PaintStrokeMode::dodge: case PaintStrokeMode::burn:
            next = tonal(current, (mode == PaintStrokeMode::dodge ? 1.F : -1.F) * coverage * rate, settings_.range);
            break;
          case PaintStrokeMode::paint: {
            // Deposition, like pickup, follows travel rather than the number of
            // dabs. Extra large-brush samples must not make paint more opaque.
            const float contact = std::clamp(coverage * strength, 0.F, 1.F);
            const float w = continuing ? static_cast<float>(-std::expm1(std::log1p(-double(contact)) *
                                                    std::max(step, 1e-9) / .05)) : contact;
            const auto* paint = paint_at(x, y);
            // Coverage is spatial compositing, separate from pigment concentration.
            for (std::size_t c = 0; c < 4; ++c) next[c] += (paint[c] - seen[c]) * w;
            break;
          }
          case PaintStrokeMode::erase: case PaintStrokeMode::clone: case PaintStrokeMode::liquify:
          case PaintStrokeMode::heal: break;
        }
        if (settings_.backdrop) next = next == seen ? current : paint_composite::solve(layer, next, current, below);
        next[3] = std::clamp(next[3], 0.F, 1.F);
        for (std::size_t c = 0; c < 3; ++c) next[c] = std::clamp(next[c], 0.F, next[3]);
        for (std::size_t c = 0; c < 4; ++c) stored[c] = static_cast<std::uint16_t>(next[c] * 65535.F + .5F);
        tile->touched[index] = 1;
      }
  };
  const auto pickup_area = smearing ? canvas_.size() / 4 : 0;
  paint_stroke_parallel(pickup_blocks + bands.size(), area * (mixing ? kPigmentWork : 4) + pickup_area * kPigmentWork,
                        [&](std::size_t i) { i < pickup_blocks ? pickup_block(i) : paint_band(i - pickup_blocks); });
  for (auto& [key, tile] : footprint_tiles_) tile->footprint = kClean;
  if (mode == PaintStrokeMode::smudge) {
    read_region(rect[0], rect[1], rect[2], rect[3], pickup_);
    pickup_rect_ = rect;
    pickup_center_ = center;
    picked_up_ = true;
  }
  if (mixing && settings_.mix_dull) {
    if (picked_up_) {
      paint_pigment::Mixer paint_mix;
      carried_ = paint_mix.mix(carried_.data(), average.data(), pickup);
    }
    picked_up_ = true;
  } else if (mixing) {
    std::swap(pickup_, next_pickup_);
    pickup_rect_ = rect;
    pickup_center_ = center;
    picked_up_ = true;
  }
}

// Feedback modes keep the result in the working copy; pixels no dab changed
// keep their pre-stroke bytes exactly.
void PaintLayerStroke::composite_feedback(Work& tile, int y0, int y1) const {
  for (int y = y0; y <= y1; ++y)
    for (int x = tile.dirty[0]; x <= tile.dirty[2]; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      if (!tile.touched[index]) continue;
      const std::uint16_t* stored = tile.working.data() + index * 4;
      tile.result->set_pixel(index, {float(stored[0]) * kUnit, float(stored[1]) * kUnit,
                                     float(stored[2]) * kUnit, float(stored[3]) * kUnit});
    }
}

// Dodge and Burn without Build Up: the stroke's accumulated coverage, capped by
// its exposure, sets the stops applied once to the pre-stroke pixels.
void PaintLayerStroke::composite_tonal(const PaintTileKey& key, Work& tile, int y0, int y1) const {
  const float sign = settings_.mode == PaintStrokeMode::dodge ? 1.F : -1.F;
  const float cap = static_cast<float>(settings_.opacity);
  for (int y = y0; y <= y1; ++y)
    for (int x = tile.dirty[0]; x <= tile.dirty[2]; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      const float mask = tile.mask[index] * (settings_.selection ? settings_.selection->at(
          std::int64_t(key.x) * kPaintTileSize + x, std::int64_t(key.y) * kPaintTileSize + y) / 255.F : 1.F);
      if (mask <= 0.F || !tile.base || tile.base->transparent(index)) continue;
      tile.result->set_pixel(index, tonal(tile.base->pixel(index), sign * mask * cap, settings_.range));
    }
}

// Clone Stamp: the stroke's accumulated coverage, capped by Opacity, lays the
// pre-stroke picture from clone_offset over the pre-stroke pixels. The source
// never sees this stroke, so a long stroke cannot repeat what it just cloned and
// a stroke over its own source stays clean. A transparent source leaves the
// pixels below it alone, as Normal painting does.
void PaintLayerStroke::composite_clone(const PaintTileKey& key, Work& tile, int y0, int y1) const {
  const float cap = static_cast<float>(settings_.opacity);
  const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
  const int x0 = tile.dirty[0], x1 = tile.dirty[2];
  const auto count = std::int64_t(x1 - x0 + 1);
  const bool bytes8 = format_ == PaintPixelFormat::rgba8;
  const auto layer = seen_layer(settings_);
  // A plain layer can hold the source itself. Any other layer is solved back, so
  // the picture matches the source at the layer's opacity and blend mode.
  const bool solved = settings_.backdrop && (layer.opacity < 1.F || layer.mode != BlendMode::normal);
  const auto under_tile = solved ? settings_.backdrop->tile(key) : nullptr;
  // Not thread_local: rendering a backdrop tile on first read may run other pool work on this thread.
  std::vector<float> row(std::size_t(count) * 4);
  for (int y = y0; y <= y1; ++y) {
    read_row(ox + x0 + settings_.clone_offset[0], oy + y + settings_.clone_offset[1], count, row.data());
    for (int x = x0; x <= x1; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      const float mask = tile.mask[index];
      if (mask <= 0.F) continue;
      const float* source = row.data() + std::size_t(x - x0) * 4;
      if (source[3] <= 0.F) continue;
      const float selection = settings_.selection ? settings_.selection->at(ox + x, oy + y) / 255.F : 1.F;
      if (selection <= 0.F) continue;
      const float alpha = std::min(mask, 1.F) * cap * selection;
      const PaintPixel current = tile.base && !tile.base->transparent(index) ? tile.base->pixel(index) : PaintPixel{};
      PaintPixel out{};
      if (solved) {
        const PaintPixel below = backdrop_pixel(under_tile.get(), index);
        const PaintPixel seen = paint_composite::visible(layer, current, below);
        for (std::size_t c = 0; c < 4; ++c) out[c] = source[c] * alpha + seen[c] * (1.F - source[3] * alpha);
        out = paint_composite::solve(layer, out, current, below);
      } else {
        for (std::size_t c = 0; c < 4; ++c) out[c] = source[c] * alpha + current[c] * (1.F - source[3] * alpha);
      }
      // Full coverage copies: round instead of dithering so 8-bit paint keeps its bytes.
      if (bytes8 && alpha >= 1.F) tile.result->set_rgba8(index, PaintTile::encode_rgba8(out, .5F));
      else tile.result->set_pixel(index, out);
    }
  }
}

// Spot Healing: the solved replacement fades in over the pre-stroke pixels by the
// stroke's coverage. Like Reconstruct it can leave a pixel transparent, and with Sample
// All Layers it writes only the layer, solved back as Clone Stamp does.
void PaintLayerStroke::composite_heal(const PaintTileKey& key, Work& tile, int y0, int y1) const {
  const float* healed = heal_ ? heal_->healed_tile(key) : nullptr;
  if (!healed) return;
  const float cap = static_cast<float>(settings_.opacity);
  const bool soft_edge_applied = heal_->applies_coverage();
  const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
  const int x0 = tile.dirty[0], x1 = tile.dirty[2];
  const bool bytes8 = format_ == PaintPixelFormat::rgba8;
  const auto layer = seen_layer(settings_);
  const bool solved = settings_.backdrop && (layer.opacity < 1.F || layer.mode != BlendMode::normal);
  const auto under_tile = solved ? settings_.backdrop->tile(key) : nullptr;
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      const float mask = tile.mask[index];
      if (mask <= 0.F) continue;
      const float selection = settings_.selection ? settings_.selection->at(ox + x, oy + y) / 255.F : 1.F;
      if (selection <= 0.F) continue;
      const float alpha = (soft_edge_applied ? 1.F : paint_heal_strength(mask)) * cap * selection;
      const float* source = healed + index * 4;
      // Empty pixels under the stroke have no replacement and stay as they are.
      if (source[3] <= 0.F) continue;
      const PaintPixel current = tile.base && !tile.base->transparent(index) ? tile.base->pixel(index) : PaintPixel{};
      PaintPixel out{};
      if (solved) {
        const PaintPixel below = backdrop_pixel(under_tile.get(), index);
        const PaintPixel seen = paint_composite::visible(layer, current, below);
        for (std::size_t c = 0; c < 4; ++c) out[c] = source[c] * alpha + seen[c] * (1.F - alpha);
        out = paint_composite::solve(layer, out, current, below);
      } else {
        for (std::size_t c = 0; c < 4; ++c) out[c] = source[c] * alpha + current[c] * (1.F - alpha);
      }
      if (bytes8 && alpha >= 1.F) tile.result->set_rgba8(index, PaintTile::encode_rgba8(out, .5F));
      else tile.result->set_pixel(index, out);
    }
  }
}

// Reconstruct to a snapshot: the stroke's accumulated coverage, capped by Strength,
// fades the pre-stroke pixels to the snapshot's. Unlike Clone Stamp a transparent
// snapshot pixel removes paint, and full coverage returns the snapshot's exact bytes.
void PaintLayerStroke::composite_restore(const PaintTileKey& key, Work& tile, int y0, int y1) const {
  const float cap = static_cast<float>(settings_.opacity);
  const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
  const auto found = settings_.restore_tiles->find(key);
  const PaintTile* source = found != settings_.restore_tiles->end() ? found->second.get() : nullptr;
  const bool bytes8 = format_ == PaintPixelFormat::rgba8;
  const bool same_bytes = bytes8 && (!source || source->format() == format_);
  for (int y = y0; y <= y1; ++y)
    for (int x = tile.dirty[0]; x <= tile.dirty[2]; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      const float mask = tile.mask[index];
      if (mask <= 0.F) continue;
      const float selection = settings_.selection ? settings_.selection->at(ox + x, oy + y) / 255.F : 1.F;
      if (selection <= 0.F) continue;
      const float alpha = std::min(mask, 1.F) * cap * selection;
      if (alpha >= 1.F && same_bytes) {
        std::array<std::uint8_t, 4> stored{};
        if (source) std::copy_n(source->bytes().data() + index * 4, 4, stored.data());
        tile.result->set_rgba8(index, stored);
        continue;
      }
      const PaintPixel target = source && !source->transparent(index) ? source->pixel(index) : PaintPixel{};
      const PaintPixel current = tile.base && !tile.base->transparent(index) ? tile.base->pixel(index) : PaintPixel{};
      PaintPixel out{};
      for (std::size_t c = 0; c < 4; ++c) out[c] = current[c] + (target[c] - current[c]) * alpha;
      tile.result->set_pixel(index, out);
    }
}

}  // namespace vecto::core
