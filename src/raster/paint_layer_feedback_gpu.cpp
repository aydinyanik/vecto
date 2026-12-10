#include "vecto/core/paint_layer_stroke.hpp"
#include "paint_blur_field.hpp"
#include "paint_dab_setup.hpp"
#include "paint_stroke_parallel.hpp"
#include "vecto/core/half_float.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {

std::uint16_t unorm16(float v) noexcept { return static_cast<std::uint16_t>(std::clamp(v, 0.F, 1.F) * 65535.F + .5F); }

// A tile's pre-stroke pixels as the 16-bit working copy allocate() makes.
void working_from(const PaintTile& tile, std::vector<std::uint16_t>& out) {
  out.assign(kPaintTilePixels * 4, 0);
  for (std::size_t i = 0; i < kPaintTilePixels; ++i) {
    if (tile.transparent(i)) continue;
    const auto p = tile.pixel(i);
    for (std::size_t c = 0; c < 4; ++c) out[i * 4 + c] = unorm16(p[c]);
  }
}

}  // namespace

PaintMixGpuStroke* PaintLayerStroke::gpu_mixing() {
  if (!mix_gpu_begun_) {
    mix_gpu_begun_ = true;
    PaintMixGpuSettings gpu;
    gpu.source = source_;
    gpu.strength = static_cast<float>(settings_.opacity);
    gpu.format = format_;
    gpu.smudge = settings_.mode == PaintStrokeMode::smudge;
    if (settings_.mode == PaintStrokeMode::liquify) {
      gpu.liquify = settings_.liquify;
      gpu.liquify_tool = settings_.liquify_tool;
      gpu.liquify_reverse = settings_.liquify_reverse;
    }
    gpu.dull = settings_.mix_dull;
    gpu.softening = settings_.mix_dull ? 0.F : settings_.mix_softening;
    gpu.backdrop = settings_.backdrop != nullptr;
    gpu.layer_opacity = std::clamp(settings_.layer_opacity, 0.F, 1.F);
    gpu.layer_blend = settings_.layer_blend;
    gpu.layer_blend_space = settings_.layer_blend_space;
    if (settings_.selection) gpu.selection = *settings_.selection;
    gpu.protect_alpha = settings_.protect_alpha;
    gpu.display = settings_.mix_gpu_display;
    const auto trace_start = std::chrono::steady_clock::now();
    mix_gpu_ = settings_.mix_gpu->begin(gpu);
    VECTO_PAINT_TRACE("stroke mixes on %s (begin %.1f ms) format=%d backdrop=%d selection=%d",
                      mix_gpu_ ? "GPU" : "CPU", paint_trace_since(trace_start), int(format_), int(gpu.backdrop), int(settings_.selection.has_value()));
  }
  return mix_gpu_.get();
}

void PaintLayerStroke::footprint_box(const DabSetup& setup) {
  for (const auto& [key, tile] : setup.spans) {
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    const DirtyRect box{int(std::max<std::int64_t>(setup.x0 - ox, 0)), int(std::max<std::int64_t>(setup.y0 - oy, 0)),
                        int(std::min<std::int64_t>(setup.x1 - ox, kPaintTileSize - 1)),
                        int(std::min<std::int64_t>(setup.y1 - oy, kPaintTileSize - 1))};
    auto& f = tile->footprint;
    if (f[0] > f[2]) footprint_tiles_.push_back({key, tile});
    f = {std::min(f[0], box[0]), std::min(f[1], box[1]), std::max(f[2], box[2]), std::max(f[3], box[3])};
  }
}

bool PaintLayerStroke::gpu_footprint(const PaintDab& dab, const DabSetup& setup) {
  if ((settings_.mode != PaintStrokeMode::paint && settings_.mode != PaintStrokeMode::smudge &&
       settings_.mode != PaintStrokeMode::liquify) ||
      !settings_.mix_gpu || settings_.wrap || settings_.dab_colors ||
      setup.tip_layers.size() > kPaintMixGpuTextures)
    return false;
  auto* gpu = gpu_mixing();
  if (!gpu || !gpu->rasterizes()) return false;
  PaintMixGpuShape shape;
  shape.tip = dab.tip;
  shape.center = {dab.x, dab.y};
  shape.inverse = setup.inverse;
  shape.box = {float(setup.box[0]), float(setup.box[1]), float(setup.box[2]), float(setup.box[3])};
  shape.quadratic = {float(setup.a), float(setup.cross), float(setup.cy)};
  shape.radius = float(setup.radius_px);
  shape.falloff_steps = float(paint_falloff_steps(setup.radius_px));
  shape.hardness = float(std::clamp(dab.hardness, 0.0, 1.0));
  shape.flow = setup.flow;
  shape.ceiling = setup.ceiling;
  shape.shaped = setup.shaped;
  shape.aliased = setup.aliased;
  shape.textured = setup.textured;
  if (setup.rings) shape.rings = *setup.rings;
  shape.isotropic_scale = setup.isotropic_scale;
  shape.depth = setup.depth;
  shape.soft = setup.soft;
  shape.texels = setup.texels;
  shape.texel_origin = setup.texel_origin;
  if (setup.image) {
    shape.image_level = int(setup.image - setup.tip->image.data());
    shape.image_scale = {setup.image_sx, setup.image_sy};
  }
  shape.shading = setup.shading;
  if (setup.frame) shape.pressure = setup.frame->pressure;
  for (const auto& [t, p, scale, canvas, map] : setup.tip_layers) {
    const auto& layer = *t->layer;
    PaintMixGpuTexture texture;
    texture.source = layer.source.get();
    if (t->aux) texture.aux = layer.aux.get();
    texture.level = p.level;
    // Image grain samples t scaled by its aspect (paint_texture_value).
    const double aspect = layer.image ? layer.aspect : 1.0;
    texture.s = {double(p.cosine * scale), double(p.sine * scale), layer.offset_s};
    texture.t = {double(-p.sine * scale) * aspect, double(p.cosine * scale) * aspect, layer.offset_t * aspect};
    if (canvas) {
      texture.s = {map[0], map[1], map[2]};
      texture.t = {map[3] * aspect, map[4] * aspect, map[5] * aspect};
    }
    texture.height = layer.height;
    texture.kind = layer.kind;
    texture.image = layer.image;
    texture.invert = layer.invert;
    texture.deposition = layer.deposition;
    texture.blend = layer.blend;
    texture.opacity = layer.opacity;
    texture.brightness = layer.brightness;
    texture.contrast = layer.contrast;
    texture.strength = p.strength;
    texture.deposition_softness = layer.deposition_softness;
    shape.textures.push_back(std::move(texture));
  }
  const auto& spans = setup.spans;
  const bool allocated = std::all_of(spans.begin(), spans.end(), [](const DabSetup::Span& span) { return span.tile->result.has_value(); });
  paint_stroke_parallel(spans.size(), allocated ? 0 : spans.size() * kPaintTilePixels,
                        [&](std::size_t index) { allocate(*spans[index].tile); });
  footprint_box(setup);
  // Which pixels the coverage reaches is known only on the GPU: the whole box changes.
  for (const auto& [key, tile] : spans)
    for (auto* rect : {&tile->dirty, &tile->since_rewind, &tile->painted}) {
      const auto& f = tile->footprint;
      *rect = {std::min((*rect)[0], f[0]), std::min((*rect)[1], f[1]), std::max((*rect)[2], f[2]), std::max((*rect)[3], f[3])};
    }
  if (!spans.empty()) changed_ = true;
  gpu_dab_.shape = std::move(shape);
  return true;
}

// The GPU holds the working pixels of every tile under a dab once it has read
// them, and publishes them itself; the CPU's copies are read back only when the
// stroke drops to the CPU. The CPU rasterizes the dab's coverage unless the GPU
// does (gpu_footprint).
bool PaintLayerStroke::gpu_mix_dab(const PaintDab& dab, const GpuMixDab& mix) {
  auto& gpu = gpu_dab_;
  const bool rasterized = gpu.shape.has_value();
  bool coverage_consumed = false;
  // A failed dab hands the stroke to the CPU, which then rasterizes the coverage itself.
  const auto fail = [&] {
    drop_gpu();
    if (rasterized || coverage_consumed) {
      for (auto& [key, tile] : footprint_tiles_) tile->footprint = kClean;
      footprint_tiles_.clear();
      gpu.shape.reset();
      render_once(dab, Target::footprint);
    }
    return false;
  };
  if (!gpu_mixing()) return false;
  const auto& rect = mix.rect;
  // Smudge also reads the canvas one step behind the dab.
  auto reads = rect;
  if (settings_.mode == PaintStrokeMode::smudge && picked_up_) {
    reads[0] = std::min(rect[0], rect[0] - mix.shift[0]);
    reads[1] = std::min(rect[1], rect[1] - mix.shift[1]);
    reads[2] = std::max(rect[2], rect[2] - mix.shift[0]);
    reads[3] = std::max(rect[3], rect[3] - mix.shift[1]);
  }
  std::vector<std::uint16_t> converted;
  for (auto ty = paint_blur::floor_div(reads[1], kPaintTileSize); ty <= paint_blur::floor_div(reads[3], kPaintTileSize); ++ty)
    for (auto tx = paint_blur::floor_div(reads[0], kPaintTileSize); tx <= paint_blur::floor_div(reads[2], kPaintTileSize); ++tx) {
      const PaintTileKey key{static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)};
      if (mix_gpu_->resident(key)) continue;
      const auto found = work_.find(key);
      const PaintTile* before = nullptr;
      if (found != work_.end()) before = found->second.base.get();
      else if (const auto b = base_.find(key); b != base_.end()) before = b->second.get();
      PaintMixGpuStroke::Upload upload{nullptr, nullptr, before, nullptr};
      if (found != work_.end() && !found->second.working.empty()) {
        upload.working = found->second.working.data();
        // CPU dabs painted it before the GPU took over: publication still
        // compares with the pre-stroke copy.
        const auto& touched = found->second.touched;
        if (std::find(touched.begin(), touched.end(), std::uint8_t{1}) != touched.end()) {
          if (before) working_from(*before, converted);
          else converted.assign(kPaintTilePixels * 4, 0);
          upload.original = converted.data();
        }
      } else if (before) {
        working_from(*before, converted);
        upload.working = converted.data();
      }
      const auto backdrop = settings_.backdrop ? settings_.backdrop->tile(key) : nullptr;
      if (backdrop) upload.backdrop = backdrop->data();
      if (!mix_gpu_->upload(key, upload)) return fail();
    }
  if (settings_.mode == PaintStrokeMode::liquify) {
    if (!settings_.liquify) return fail();
    // The pixels this dab can resample from, as the session began.
    const auto& m = dab.axes;
    const auto reach = paint_liquify_reach(std::sqrt(std::abs(m[0] * m[3] - m[1] * m[2])), std::hypot(mix.travel[0], mix.travel[1]));
    std::vector<PaintMixGpuStroke::Origin> origins;
    std::vector<const PaintTile*> sources;
    for (auto ty = paint_blur::floor_div(rect[1] - reach, kPaintTileSize); ty <= paint_blur::floor_div(rect[3] + reach, kPaintTileSize); ++ty)
      for (auto tx = paint_blur::floor_div(rect[0] - reach, kPaintTileSize); tx <= paint_blur::floor_div(rect[2] + reach, kPaintTileSize); ++tx) {
        const PaintTileKey key{static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty)};
        if (mix_gpu_->has_origin(key)) continue;
        const auto found = settings_.liquify->origin.find(key);
        origins.push_back({key, nullptr});
        sources.push_back(found != settings_.liquify->origin.end() ? found->second.get() : nullptr);
      }
    if (!origins.empty()) {
      std::vector<std::vector<std::uint16_t>> pixels(origins.size());
      paint_stroke_parallel(origins.size(), origins.size() * kPaintTilePixels, [&](std::size_t i) {
        if (sources[i]) working_from(*sources[i], pixels[i]);
      });
      for (std::size_t i = 0; i < origins.size(); ++i)
        if (sources[i]) origins[i].working = pixels[i].data();
      if (!mix_gpu_->upload_origins(origins)) return fail();
    }
    gpu.center = {dab.x, dab.y};
    gpu.axes = dab.axes;
    gpu.travel = mix.travel;
  }
  const auto width = rect[2] - rect[0] + 1;
  gpu.rect = rect;
  if (rasterized) gpu.coverage.clear();
  else gpu.coverage.assign(std::size_t(width * (rect[3] - rect[1] + 1) * 4), 0);
  // Bands of rows rather than whole tiles, so a dab's few tiles spread over the lanes.
  constexpr int kBandRows = 16;
  struct Band { std::size_t tile; int first, last; };
  std::vector<Band> bands;
  std::size_t area = 0;
  for (std::size_t t = 0; t < footprint_tiles_.size(); ++t) {
    const auto& [key, tile] = footprint_tiles_[t];
    const auto& f = tile->footprint;
    for (int row = f[1]; row <= f[3]; row += kBandRows) bands.push_back({t, row, std::min(row + kBandRows - 1, f[3])});
    area += std::size_t(f[2] - f[0] + 1) * std::size_t(f[3] - f[1] + 1);
  }
  // The CPU pass's bookkeeping in the same sweep: the dab's coverage is spent
  // and its covered pixels are changed; a failed submission reconstructs coverage.
  if (!rasterized) paint_stroke_parallel(bands.size(), area * 4, [&](std::size_t b) {
    const auto& band = bands[b];
    const auto& [key, tile] = footprint_tiles_[band.tile];
    const auto& f = tile->footprint;
    const std::int64_t ox = std::int64_t(key.x) * kPaintTileSize, oy = std::int64_t(key.y) * kPaintTileSize;
    for (int y = band.first; y <= band.last; ++y)
      for (int x = f[0]; x <= f[2]; ++x) {
        const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
        const float mask = tile->mask[index];
        if (mask <= 0.F) continue;
        tile->mask[index] = 0.F;
        const float coverage = settings_.selection ? mask * float(settings_.selection->at(ox + x, oy + y)) / 255.F : mask;
        auto* out = gpu.coverage.data() + std::size_t(((oy + y - rect[1]) * width + ox + x - rect[0]) * 4);
        out[0] = unorm16_to_half(unorm16(mask));
        out[1] = unorm16_to_half(unorm16(coverage));
        if (coverage > 0.F) tile->touched[index] = 1;
      }
  });
  coverage_consumed = !rasterized;
  gpu.shift = mix.shift;
  gpu.picked_up = picked_up_;
  gpu.continuing = mix.continuing;
  gpu.step = static_cast<float>(mix.step);
  gpu.fresh = mix.fresh;
  gpu.pickup = mix.pickup;
  gpu.blur_sigma = !settings_.mix_dull && dab.mix_blur >= .5F ? dab.mix_blur / 2 : 0.F;
  for (auto& [key, tile] : footprint_tiles_) tile->footprint = kClean;
  if (!mix_gpu_->dab(gpu)) return fail();
  if (!settings_.mix_dull) {
    pickup_rect_ = rect;
    pickup_center_ = mix.center;
  }
  picked_up_ = true;
  return true;
}

bool PaintLayerStroke::gpu_resident(const PaintTileKey& key, const Work& tile) const {
  return mix_gpu_ && !tile.working.empty() && mix_gpu_->resident(key);
}

bool PaintLayerStroke::publish_gpu(std::span<const std::pair<const PaintTileKey*, Work*>> tiles) {
  deferred_ = false;
  if (!mix_gpu_) return true;
  if (!finishing_ && mix_gpu_->shows()) {
    // The canvas shows the GPU's pixels: nothing is read back until finish().
    std::vector<PaintMixGpuStroke::Show> shown;
    std::vector<Work*> works;
    for (const auto& [key, tile] : tiles)
      if (gpu_resident(*key, *tile)) {
        shown.push_back({*key, tile->dirty});
        works.push_back(tile);
      }
    if (shown.empty()) return true;
    auto handles = mix_gpu_->show(shown);
    if (handles.empty()) {
      deferred_ = true;
      return true;
    }
    for (std::size_t i = 0; i < works.size(); ++i) {
      auto& tile = *works[i];
      tile.shown = {std::min(tile.shown[0], tile.dirty[0]), std::min(tile.shown[1], tile.dirty[1]),
                    std::max(tile.shown[2], tile.dirty[2]), std::max(tile.shown[3], tile.dirty[3])};
      tile.gpu_pixels = std::move(handles[i]);
    }
    return true;
  }
  std::vector<PaintMixGpuStroke::Publish> published;
  for (const auto& [key, tile] : tiles)
    if (gpu_resident(*key, *tile)) published.push_back({*key, tile->dirty, &*tile->result});
  if (published.empty() || mix_gpu_->publish(published)) return true;
  drop_gpu();
  return false;
}

// Coverage the GPU rasterizes never reaches the CPU: a pixel counts as touched
// once its working value leaves the pre-stroke one allocate() gave it, so the
// pixels no dab changed keep their pre-stroke bytes exactly.
void PaintLayerStroke::mark_changed(std::span<const std::pair<Work*, DirtyRect>> tiles) {
  struct Row { Work* tile; int x0, x1, y; };
  std::vector<Row> rows;
  std::size_t area = 0;
  for (const auto& [tile, rect] : tiles)
    for (int y = rect[1]; y <= rect[3]; ++y) {
      rows.push_back({tile, rect[0], rect[2], y});
      area += std::size_t(rect[2] - rect[0] + 1);
    }
  paint_stroke_parallel(rows.size(), area, [&](std::size_t r) {
    const auto& [tile, x0, x1, y] = rows[r];
    const auto* base = tile->base.get();
    for (int x = x0; x <= x1; ++x) {
      const auto index = std::size_t(y) * kPaintTileSize + std::size_t(x);
      if (tile->touched[index]) continue;
      std::array<std::uint16_t, 4> before{};
      if (base && !base->transparent(index)) {
        const auto p = base->pixel(index);
        for (std::size_t c = 0; c < 4; ++c) before[c] = unorm16(p[c]);
      }
      if (!std::equal(before.begin(), before.end(), tile->working.data() + index * 4)) tile->touched[index] = 1;
    }
  });
}

void PaintLayerStroke::drop_gpu() {
  if (mix_gpu_) {
    std::vector<PaintMixGpuStroke::Read> reads;
    std::vector<std::pair<Work*, DirtyRect>> read;
    for (auto& [key, tile] : work_)
      if (!tile.working.empty() && mix_gpu_->resident(key)) {
        reads.push_back({key, {0, 0, kPaintTileSize - 1, kPaintTileSize - 1}, tile.working.data()});
        read.push_back({&tile, {0, 0, kPaintTileSize - 1, kPaintTileSize - 1}});
      }
    if (mix_gpu_->read(reads)) mark_changed(read);
  }
  // Shown pixels now composite on the CPU like any other.
  for (auto& [key, tile] : work_) {
    tile.dirty = {std::min(tile.dirty[0], tile.shown[0]), std::min(tile.dirty[1], tile.shown[1]),
                  std::max(tile.dirty[2], tile.shown[2]), std::max(tile.dirty[3], tile.shown[3])};
    tile.shown = kClean;
  }
  mix_gpu_.reset();
  // The carried paint stayed on the GPU: the brush picks up afresh.
  picked_up_ = false;
}

}  // namespace vecto::core
