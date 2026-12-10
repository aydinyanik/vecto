#include "skia_paint_mix_gpu.hpp"
#include "output_context.hpp"
#include "skia_paint_mix_coverage.hpp"
#include "skia_paint_mix_display.hpp"
#include "skia_paint_liquify.hpp"
#include "skia_paint_mix_programs.hpp"
#include "skia_pigment_sksl.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/work_pool.hpp"
#include "include/core/SkBlender.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
#include <thread>

namespace vecto::renderer {
namespace {

using core::kPaintTileSize;
using core::PaintTileKey;
using paint_mix::programs;

// Every texture is half float: Skia renders to no 16-bit unorm surface. The
// CPU's 16-bit working copies convert on upload and read back. Pooling partials
// keep sums as block means and colors as two halves.
constexpr SkColorType kWorking = kRGBA_F16_SkColorType;
constexpr SkColorType kCoverage = kRGBA_F16_SkColorType;
constexpr SkColorType kPartial = kRGBA_F16_SkColorType;

SkImageInfo info(int width, int height, SkColorType type = kWorking) {
  return SkImageInfo::Make(width, height, type, kPremul_SkAlphaType);
}
// One tile's 16-bit working pixels as halves.
std::vector<std::uint16_t> halves(const std::uint16_t* working) {
  std::vector<std::uint16_t> out(core::kPaintTilePixels * 4);
  for (std::size_t i = 0; i < out.size(); ++i) out[i] = core::unorm16_to_half(working[i]);
  return out;
}
// A missing input samples one transparent pixel, not a color shader: a pass
// keeps one pipeline whichever inputs a stroke has (a new one compiles for
// hundreds of milliseconds mid-stroke).
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  static const auto blank = [] {
    const std::uint64_t transparent = 0;
    return SkImages::RasterFromPixmapCopy(SkPixmap(info(1, 1), &transparent, sizeof(transparent)));
  }();
  return (image ? image : blank)->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions());
}
std::int64_t floor_div(std::int64_t value, std::int64_t divisor) noexcept {
  return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}
// Resident tiles live in pages of 4 x 4 tiles laid out as on the layer: a dab's
// window is one region of a page (rarely up to four), so painting writes the
// tiles in one pass instead of painting a window and copying it to each tile.
constexpr int kPageSize = kPaintTileSize * 4;

// The cells of a `size` grid a layer rect covers: the cell, its pixels inside
// the rect and where those are in the rect.
struct Part { PaintTileKey cell; SkIRect src, dst; };
std::vector<Part> parts(const std::array<std::int64_t, 4>& rect, int size) {
  std::vector<Part> out;
  for (auto cy = floor_div(rect[1], size); cy <= floor_div(rect[3], size); ++cy)
    for (auto cx = floor_div(rect[0], size); cx <= floor_div(rect[2], size); ++cx) {
      const auto ox = cx * size, oy = cy * size;
      const auto x0 = std::max(rect[0], ox), y0 = std::max(rect[1], oy);
      const auto x1 = std::min(rect[2], ox + size - 1), y1 = std::min(rect[3], oy + size - 1);
      out.push_back({{static_cast<std::int32_t>(cx), static_cast<std::int32_t>(cy)},
                     SkIRect::MakeLTRB(int(x0 - ox), int(y0 - oy), int(x1 + 1 - ox), int(y1 + 1 - oy)),
                     SkIRect::MakeLTRB(int(x0 - rect[0]), int(y0 - rect[1]), int(x1 + 1 - rect[0]), int(y1 + 1 - rect[1]))});
    }
  return out;
}

// Pooling levels past the first add 8 x 8 blocks: short loops, as GPU threads
// that wait on many fetches in turn leave the GPU idle.
int blocks_of(int pixels) noexcept { return (pixels + 7) / 8; }
// The first pooling level's blocks are 4 x 4 pixels.
int cells_of(int pixels) noexcept { return (pixels + 3) / 4; }

// A reusable render target at least as large as asked, so dabs of slowly
// changing size reuse one texture.
struct Slot final {
  sk_sp<SkSurface> surface;
  SkSurface* get(GrDirectContext* context, int width, int height, SkColorType type) {
    if (!surface || surface->width() < width || surface->height() < height) {
      const auto bin = [](int v) { return (v + 127) / 128 * 128; };
      const int w = std::max(bin(width), surface ? surface->width() : 0);
      const int h = std::max(bin(height), surface ? surface->height() : 0);
      surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes, info(w, h, type));
    }
    return surface.get();
  }
};

class Device;

class Stroke final : public core::PaintMixGpuStroke {
 public:
  Stroke(std::shared_ptr<Device> device, const core::PaintMixGpuSettings& settings);
  ~Stroke() override;
  [[nodiscard]] bool rasterizes() const override { return rasterizes_; }
  [[nodiscard]] bool resident(PaintTileKey key) const override { return tiles_.contains(key); }
  [[nodiscard]] bool upload(PaintTileKey key, const Upload& source) override;
  [[nodiscard]] bool has_origin(PaintTileKey key) const override;
  [[nodiscard]] bool upload_origins(std::span<const Origin> tiles) override;
  [[nodiscard]] bool dab(const core::PaintMixGpuDab& dab) override;
  [[nodiscard]] bool publish(std::span<const Publish> tiles) override;
  [[nodiscard]] bool read(std::span<const Read> reads) override;
  [[nodiscard]] bool shows() const override { return display_ != nullptr; }
  [[nodiscard]] std::vector<std::shared_ptr<const core::PaintTileGpuPixels>> show(std::span<const Show> tiles) override;

 private:
  // The working pixels are at `slot` of a page; `original` is the working copy
  // of the pre-stroke pixels, `before` those pixels as the layer stores them.
  struct Tile { SkSurface* page{}; SkIPoint slot{}; sk_sp<SkImage> original, before, backdrop; };
  // Tile rects packed into one readback strip: each rect's strip position (x
  // -1 for an empty rect), the binned size read back and the end of the pack.
  struct Strip { std::vector<SkIPoint> offsets; int width{}, height{}; std::size_t last{}; };
  template <class Item>
  [[nodiscard]] bool stack(std::span<const Item> items, std::size_t first, Strip& strip) const;
  // The strip's pixels, read back synchronously; null on failure.
  [[nodiscard]] const std::uint8_t* read_strip(SkSurface* surface, const Strip& strip, SkColorType type);
  struct Grid { sk_sp<SkImage> image; float factor{1}; SkV2 cell{}, halo{}, size{}; };
  sk_sp<SkImage> draw(Slot& slot, int width, int height, sk_sp<SkShader> shader, SkColorType type = kWorking);
  // The tiles' pixels (or backdrops) under the dab rect, as one window.
  sk_sp<SkImage> window(Slot& slot, const std::array<std::int64_t, 4>& rect, int width, int height, bool backdrop);
  // paint_pigment::Average of `image` weighted by the dab's mask: the color,
  // then whether it is uniform.
  sk_sp<SkImage> pool(const sk_sp<SkImage>& image, const sk_sp<SkImage>& coverage, int width, int height);
  // paint_blur::blur of the held paint around the rect (Blur Size is two sigma).
  Grid blur(const sk_sp<SkImage>& held, const std::array<std::int64_t, 4>& rect, double sigma);
  // What the brush sees of `canvas`: the layer, or the layer drawn over the backdrop.
  sk_sp<SkImage> seen_of(const sk_sp<SkImage>& canvas, const sk_sp<SkImage>& under, int width, int height);
  // Draws a dab's result straight into the pages under its rect.
  void deposit(const std::array<std::int64_t, 4>& rect, const sk_sp<SkShader>& shader);
  // One Smudge dab; the caller holds the lock.
  bool smudge(const core::PaintMixGpuDab& dab, const sk_sp<SkShader>& rasterized, const sk_sp<SkImage>& packed);
  // One Liquify dab: only the displacement changes, until flush_liquify. The caller holds the lock.
  bool liquify(const core::PaintMixGpuDab& dab, const sk_sp<SkShader>& rasterized, const sk_sp<SkImage>& packed);
  // The pixels of every Liquify dab since the last read, resampled once. Before
  // anything reads the pages, with the lock held.
  void flush_liquify();
  paint_mix::LiquifyField* liquify_field() const;
  void layer_uniforms(SkRuntimeShaderBuilder& builder) const;
  void carried_uniforms(SkRuntimeShaderBuilder& builder, const core::PaintMixGpuDab& dab) const;

  std::shared_ptr<Device> device_;
  GrDirectContext* context_;
  core::PaintMixGpuSettings settings_;
  std::map<PaintTileKey, Tile> tiles_;
  std::map<PaintTileKey, sk_sp<SkSurface>> pages_;
  std::shared_ptr<paint_mix::Display> display_;  // the canvas shows the stroke from the GPU
  Slot coverage_, packed_, canvas_, under_, seen_, held_, mean_, readback_, published_;
  std::vector<std::uint8_t> readback_pixels_;
  std::array<Slot, 2> grid_, partial_, pickup_, carried_;
  std::size_t pickup_index_{}, carried_index_{};
  std::array<std::int64_t, 2> pickup_origin_{};  // layer pixel of the carried paint's window pixel 0
  std::array<int, 2> pickup_size_{};
  bool rasterizes_{};
  sk_sp<SkImage> selection_;
  core::PixelRect selection_bounds_{};
  std::map<PaintTileKey, SkIRect> liquify_pending_;  // per page: page-local pixels to resample
};

// A session's textures outlive its strokes, so they keep the device alive and
// return their GPU objects to the context's caches with the context held.
struct LiquifyHolder final {
  std::shared_ptr<Device> device;
  paint_mix::LiquifyField field;
  LiquifyHolder(std::shared_ptr<Device> owner, GrDirectContext* context);
  ~LiquifyHolder();
};

class Device final : public core::PaintMixGpu, public std::enable_shared_from_this<Device> {
 public:
  // The context and every pass's pipeline take up to two seconds to prepare
  // with cold shader caches: the first request (the canvas asks while a mixing
  // brush hovers) starts that in the background. A stroke begun meanwhile
  // waits for it on its worker, its dabs queueing: mixing the whole stroke on
  // the CPU instead runs some 40 times slower, and pen-up waited for that.
  void prepare() override {
    if (auto idle = State::idle; state_.compare_exchange_strong(idle, State::preparing)) {
      VECTO_PAINT_TRACE("gpu prepare start");
      std::thread([self = shared_from_this()] { self->get_ready(); }).detach();
    }
  }
  [[nodiscard]] std::unique_ptr<core::PaintMixGpuStroke> begin(const core::PaintMixGpuSettings& settings) override {
    prepare();
    {
      std::unique_lock lock(settle_mutex_);
      settled_.wait_for(lock, kPreparationLimit, [this] { return state_ != State::preparing; });
    }
    if (state_ != State::ready) return nullptr;
    const std::lock_guard lock(mutex);
    return std::make_unique<Stroke>(shared_from_this(), settings);
  }
  std::mutex mutex;  // held while any stroke uses the context
  sk_sp<GrDirectContext> context;
  bool rasterizes{};  // the coverage passes compiled and alpha targets render
  paint_mix::CoverageImages images;

 private:
  enum class State { idle, preparing, ready, unusable };
  // A stroke mixes on the CPU after this, should a driver stall preparation.
  static constexpr std::chrono::seconds kPreparationLimit{20};
  void get_ready() {
    bool usable = false;
    try {
      const auto trace_start = std::chrono::steady_clock::now();
      {
        const std::lock_guard lock(mutex);
        usable = initialize();
      }
      VECTO_PAINT_TRACE("gpu context %.1f ms usable=%d", core::paint_trace_since(trace_start), int(usable));
      const auto trace_warm = std::chrono::steady_clock::now();
      usable = usable && warm();
      VECTO_PAINT_TRACE("gpu warm %.1f ms usable=%d", core::paint_trace_since(trace_warm), int(usable));
    } catch (const std::exception&) {
      usable = false;
    }
    const std::lock_guard lock(mutex);
    if (!usable) {
      images.clear();
      context.reset();
    }
    state_ = usable ? State::ready : State::unusable;
    { const std::lock_guard settle(settle_mutex_); }
    settled_.notify_all();
  }
  // Runs every pass once (Smear with Mix Blur, Softening and Sample All Layers,
  // Dull, then Smear without them), over enough pixels for a second pooling
  // level. A pipeline missed here compiles in a stroke's dab instead.
  bool warm();
  bool initialize() {
    context = make_output_context();
    if (!context || !context->colorTypeSupportedAsSurface(kWorking) || !programs().valid())
      return false;
    rasterizes = paint_mix::coverage_programs_valid();
    return exact();
  }
  // Paint must survive tile copies and shader reads unchanged.
  bool exact() {
    constexpr int kCount = 64;
    std::array<std::uint16_t, kCount * 4> values{}, back{};
    for (std::size_t i = 0; i < values.size(); ++i)
      values[i] = core::float_to_half(i % 4 == 3 ? 1.F : float((i * 40503U + 7U) % 65536U) / 65535.F);
    auto source = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, info(kCount, 1));
    auto copied = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, info(kCount, 1));
    auto read = SkSurfaces::RenderTarget(context.get(), skgpu::Budgeted::kYes, info(kCount, 1));
    if (!source || !copied || !read) return false;
    source->writePixels(SkPixmap(info(kCount, 1), values.data(), kCount * 8), 0, 0);
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    copied->getCanvas()->drawImageRect(source->makeImageSnapshot(), SkRect::MakeIWH(kCount, 1), SkRect::MakeIWH(kCount, 1),
                                       SkSamplingOptions(), &paint, SkCanvas::kStrict_SrcRectConstraint);
    SkRuntimeShaderBuilder builder(programs().copy);
    builder.child("source") = raw(copied->makeImageSnapshot());
    paint.setShader(builder.makeShader());
    read->getCanvas()->drawRect(SkRect::MakeIWH(kCount, 1), paint);
    return read->readPixels(SkPixmap(info(kCount, 1), back.data(), kCount * 8), 0, 0) && back == values;
  }
  std::atomic<State> state_{State::idle};
  std::mutex settle_mutex_;
  std::condition_variable settled_;
};

LiquifyHolder::LiquifyHolder(std::shared_ptr<Device> owner, GrDirectContext* context) : device(std::move(owner)), field(context) {}

LiquifyHolder::~LiquifyHolder() {
  const std::lock_guard lock(device->mutex);
  field = paint_mix::LiquifyField(nullptr);
}

// Begun with the context held.
Stroke::Stroke(std::shared_ptr<Device> device, const core::PaintMixGpuSettings& settings)
    : device_(std::move(device)), context_(device_->context.get()), settings_(settings), rasterizes_(device_->rasterizes) {
  if (settings_.liquify && !settings_.liquify->gpu_field)
    settings_.liquify->gpu_field = std::make_shared<LiquifyHolder>(device_, context_);
  if (rasterizes_ && !settings_.selection.empty()) {
    selection_bounds_ = settings_.selection.bounds();
    selection_ = paint_mix::selection_image(context_, settings_.selection);
    rasterizes_ = selection_ != nullptr;
  }
  if (const auto* gpu = gpu_device_of(*context_); settings_.display && gpu && gpu == canvas_gpu_device())
    display_ = std::make_shared<paint_mix::Display>(context_, gpu, device_->mutex);
}

// GPU objects return to the context's caches: only with the context held.
Stroke::~Stroke() {
  const std::lock_guard lock(device_->mutex);
  if (display_) display_->retire();
  tiles_.clear();
  pages_.clear();
  selection_.reset();
  for (auto* slot : {&coverage_, &packed_, &canvas_, &under_, &seen_, &held_, &mean_, &readback_, &published_}) slot->surface.reset();
  for (auto* slots : {&grid_, &partial_, &pickup_, &carried_})
    for (auto& slot : *slots) slot.surface.reset();
}

sk_sp<SkImage> Stroke::draw(Slot& slot, int width, int height, sk_sp<SkShader> shader, SkColorType type) {
  auto* surface = slot.get(context_, width, height, type);
  if (!surface || !shader) return nullptr;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  paint.setShader(std::move(shader));
  surface->getCanvas()->drawRect(SkRect::MakeIWH(width, height), paint);
  return surface->makeImageSnapshot();
}

bool Stroke::upload(PaintTileKey key, const Upload& source) {
  const std::lock_guard lock(device_->mutex);
  const auto tile_info = info(kPaintTileSize, kPaintTileSize);
  const auto row_bytes = std::size_t(kPaintTileSize) * 8;
  const auto image = [&](const SkImageInfo& image_info, const void* pixels, std::size_t row) -> sk_sp<SkImage> {
    auto surface = SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kYes, image_info);
    if (!surface) return nullptr;
    surface->writePixels(SkPixmap(image_info, pixels, row), 0, 0);
    return surface->makeImageSnapshot();
  };
  const PaintTileKey page_key{static_cast<std::int32_t>(floor_div(key.x, kPageSize / kPaintTileSize)),
                              static_cast<std::int32_t>(floor_div(key.y, kPageSize / kPaintTileSize))};
  auto& page = pages_[page_key];
  if (!page) {
    page = SkSurfaces::RenderTarget(context_, skgpu::Budgeted::kYes, info(kPageSize, kPageSize));
    if (!page) {
      pages_.erase(page_key);
      return false;
    }
    page->getCanvas()->clear(SK_ColorTRANSPARENT);
  }
  Tile tile;
  tile.page = page.get();
  tile.slot = {(key.x - page_key.x * (kPageSize / kPaintTileSize)) * kPaintTileSize,
               (key.y - page_key.y * (kPageSize / kPaintTileSize)) * kPaintTileSize};
  if (source.working) {
    const auto working = halves(source.working);
    page->writePixels(SkPixmap(tile_info, working.data(), row_bytes), tile.slot.x(), tile.slot.y());
    if (!source.original && !(tile.original = image(tile_info, working.data(), row_bytes))) return false;
  }
  if (source.original && !(tile.original = image(tile_info, halves(source.original).data(), row_bytes))) return false;
  if (source.before) {
    const auto& bytes = source.before->bytes();
    const auto type = source.before->format() == core::PaintPixelFormat::rgba8 ? kRGBA_8888_SkColorType : kWorking;
    if (!(tile.before = image(info(kPaintTileSize, kPaintTileSize, type), bytes.data(), bytes.size() / kPaintTileSize))) return false;
  }
  if (source.backdrop && !(tile.backdrop = image(tile_info, halves(source.backdrop).data(), row_bytes))) return false;
  tiles_.emplace(key, std::move(tile));
  if (display_) display_->changed(key, {0, 0, kPaintTileSize - 1, kPaintTileSize - 1});
  return true;
}

sk_sp<SkImage> Stroke::window(Slot& slot, const std::array<std::int64_t, 4>& rect, int width, int height, bool backdrop) {
  const auto tiles = parts(rect, kPaintTileSize);
  if (!std::all_of(tiles.begin(), tiles.end(), [&](const Part& part) { return tiles_.contains(part.cell); })) return nullptr;
  auto* surface = slot.get(context_, width, height, kWorking);
  if (!surface) return nullptr;
  auto* canvas = surface->getCanvas();
  if (backdrop) canvas->clear(SK_ColorTRANSPARENT);
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  for (const auto& part : backdrop ? tiles : parts(rect, kPageSize)) {
    const auto image = backdrop ? tiles_.at(part.cell).backdrop : pages_.at(part.cell)->makeImageSnapshot();
    if (image)
      canvas->drawImageRect(image, SkRect::Make(part.src), SkRect::Make(part.dst), SkSamplingOptions(), &paint,
                            SkCanvas::kStrict_SrcRectConstraint);
  }
  return surface->makeImageSnapshot();
}

sk_sp<SkImage> Stroke::pool(const sk_sp<SkImage>& image, const sk_sp<SkImage>& coverage, int width, int height) {
  constexpr int kGroups = paint_mix::kAverageGroups;
  int blocks = cells_of(width), rows = cells_of(height);
  SkRuntimeShaderBuilder first(programs().reduce_first);
  set_pigment_uniforms(first);
  first.child("paint") = raw(image);
  first.child("coverage") = raw(coverage);
  first.uniform("groups") = float(kGroups);
  first.uniform("size") = SkV2{float(width), float(height)};
  std::size_t index = 0;
  auto partial = draw(partial_[index], kGroups * blocks, rows, first.makeShader(), kPartial);
  while (partial && (blocks > 1 || rows > 1)) {
    const int next_blocks = blocks_of(blocks), next_rows = blocks_of(rows);
    SkRuntimeShaderBuilder next(programs().reduce_next);
    next.child("partial") = raw(partial);
    next.uniform("blocksIn") = float(blocks);
    next.uniform("rowsIn") = float(rows);
    next.uniform("groups") = float(kGroups);
    index ^= 1;
    partial = draw(partial_[index], kGroups * next_blocks, next_rows, next.makeShader(), kPartial);
    blocks = next_blocks;
    rows = next_rows;
  }
  if (!partial) return nullptr;
  SkRuntimeShaderBuilder color(programs().reduce_color);
  set_pigment_uniforms(color);
  color.child("partial") = raw(partial);
  return draw(mean_, 2, 1, color.makeShader());
}

Stroke::Grid Stroke::blur(const sk_sp<SkImage>& held, const std::array<std::int64_t, 4>& rect, double sigma) {
  sigma = std::max(sigma, .25);
  int factor = 1;
  while (factor < 16 && sigma / (factor * 2) >= 2) factor *= 2;
  const double s = sigma / factor;
  const int radius = std::min(64, std::max(1, int(std::lround(std::sqrt(4 * s * s + 1) / 2 - .5))));
  const auto x0 = floor_div(rect[0], factor) - 1, y0 = floor_div(rect[1], factor) - 1;
  const auto width = floor_div(rect[2], factor) + 2 - x0, height = floor_div(rect[3], factor) + 2 - y0;
  const int halo = 3 * radius + 1;
  const int grid_width = int(width) + 2 * halo, grid_height = int(height) + 2 * halo;
  Grid grid{nullptr, float(factor), {float(x0), float(y0)}, {float(halo), float(halo)}, {float(width), float(height)}};
  SkRuntimeShaderBuilder down(programs().blur_down);
  down.child("held") = raw(held);
  down.uniform("cellOrigin") = SkV2{float(x0 - halo), float(y0 - halo)};
  down.uniform("factor") = float(factor);
  down.uniform("rect") = SkV4{float(rect[0]), float(rect[1]), float(rect[2]), float(rect[3])};
  std::size_t index = 0;
  // Without downsampling the grid is the held paint itself: the first box pass
  // reads it through the averaging shader instead of a pass of its own.
  sk_sp<SkImage> image;
  if (factor > 1 && !(image = draw(grid_[index], grid_width, grid_height, down.makeShader()))) return grid;
  // Three box passes along rows, then three down columns, approximate the
  // gaussian: one pass each way runs the three.
  for (int pass = 0; pass < 2; ++pass) {
    SkRuntimeShaderBuilder box(programs().blur_box);
    box.child("source") = image ? raw(image) : down.makeShader();
    box.uniform("direction") = pass == 0 ? SkV2{1, 0} : SkV2{0, 1};
    box.uniform("radius") = float(radius);
    box.uniform("size") = SkV2{float(grid_width), float(grid_height)};
    index ^= 1;
    if (!(image = draw(grid_[index], grid_width, grid_height, box.makeShader()))) return grid;
  }
  grid.image = std::move(image);
  return grid;
}

void Stroke::layer_uniforms(SkRuntimeShaderBuilder& builder) const {
  builder.uniform("layerOpacity") = settings_.layer_opacity;
  builder.uniform("layerKind") = paint_mix::blend_kind(settings_.layer_blend);
  builder.uniform("blendCode") = paint_mix::blend_code(settings_.layer_blend);
  builder.uniform("perceptual") = settings_.layer_blend_space == core::BlendModeSpace::perceptual ? 1 : 0;
}

void Stroke::carried_uniforms(SkRuntimeShaderBuilder& builder, const core::PaintMixGpuDab& dab) const {
  builder.uniform("pickupOffset") = SkV2{float(dab.rect[0] - dab.shift[0] - pickup_origin_[0]),
                                         float(dab.rect[1] - dab.shift[1] - pickup_origin_[1])};
  builder.uniform("pickupSize") = SkV2{float(pickup_size_[0]), float(pickup_size_[1])};
  builder.uniform("pickedUp") = dab.picked_up ? 1.F : 0.F;
}

sk_sp<SkImage> Stroke::seen_of(const sk_sp<SkImage>& canvas, const sk_sp<SkImage>& under, int width, int height) {
  if (!settings_.backdrop) return canvas;
  SkRuntimeShaderBuilder builder(programs().seen);
  layer_uniforms(builder);
  builder.child("canvas") = raw(canvas);
  builder.child("under") = raw(under);
  return draw(seen_, width, height, builder.makeShader());
}

// Page pixel d is window pixel d - src + dst.
void Stroke::deposit(const std::array<std::int64_t, 4>& rect, const sk_sp<SkShader>& shader) {
  SkPaint paint;
  if (settings_.protect_alpha) {
    static const sk_sp<SkBlender> kProtect = programs().protect_alpha->makeBlender(nullptr);
    paint.setBlender(kProtect);
  } else {
    paint.setBlendMode(SkBlendMode::kSrc);
  }
  for (const auto& part : parts(rect, kPageSize)) {
    paint.setShader(shader->makeWithLocalMatrix(
        SkMatrix::Translate(float(part.src.x() - part.dst.x()), float(part.src.y() - part.dst.y()))));
    pages_.at(part.cell)->getCanvas()->drawRect(SkRect::Make(part.src), paint);
  }
}

// One Smudge dab. The canvas one step behind the brush is what the previous dab
// left there, so the dab reads it directly and whole-pixel steps resample nothing.
bool Stroke::smudge(const core::PaintMixGpuDab& dab, const sk_sp<SkShader>& rasterized, const sk_sp<SkImage>& packed) {
  const auto& rect = dab.rect;
  const std::array<std::int64_t, 4> reads{std::min(rect[0], rect[0] - dab.shift[0]), std::min(rect[1], rect[1] - dab.shift[1]),
                                          std::max(rect[2], rect[2] - dab.shift[0]), std::max(rect[3], rect[3] - dab.shift[1])};
  const int width = int(reads[2] - reads[0] + 1), height = int(reads[3] - reads[1] + 1);
  if (std::max(width, height) > context_->maxRenderTargetSize()) return false;
  const auto coverage = packed ? packed : draw(coverage_, int(rect[2] - rect[0] + 1), int(rect[3] - rect[1] + 1), rasterized, kCoverage);
  const auto canvas = window(canvas_, reads, width, height, false);
  const auto under = settings_.backdrop ? window(under_, reads, width, height, true) : nullptr;
  if (!coverage || !canvas || (settings_.backdrop && !under)) return false;
  const auto seen = seen_of(canvas, under, width, height);
  if (!seen) return false;
  SkRuntimeShaderBuilder builder(programs().smudge);
  layer_uniforms(builder);
  builder.child("canvas") = raw(canvas);
  builder.child("seen") = raw(seen);
  builder.child("under") = raw(under);
  builder.child("coverage") = raw(coverage);
  builder.uniform("readOffset") = SkV2{float(rect[0] - reads[0]), float(rect[1] - reads[1])};
  builder.uniform("shift") = SkV2{float(dab.shift[0]), float(dab.shift[1])};
  const float previous_x = float(pickup_origin_[0] - reads[0]), previous_y = float(pickup_origin_[1] - reads[1]);
  builder.uniform("previous") = SkV4{previous_x, previous_y, previous_x + float(pickup_size_[0]), previous_y + float(pickup_size_[1])};
  builder.uniform("strength") = settings_.strength;
  builder.uniform("backdrop") = settings_.backdrop ? 1.F : 0.F;
  deposit(rect, builder.makeShader());
  pickup_origin_ = {rect[0], rect[1]};
  pickup_size_ = {int(rect[2] - rect[0] + 1), int(rect[3] - rect[1] + 1)};
  context_->flushAndSubmit(GrSyncCpu::kNo);
  return true;
}

paint_mix::LiquifyField* Stroke::liquify_field() const {
  return settings_.liquify ? &static_cast<LiquifyHolder*>(settings_.liquify->gpu_field.get())->field : nullptr;
}

bool Stroke::has_origin(PaintTileKey key) const {
  const std::lock_guard lock(device_->mutex);
  const auto* field = liquify_field();
  return !field || field->has_origin(key);
}

bool Stroke::upload_origins(std::span<const Origin> tiles) {
  const std::lock_guard lock(device_->mutex);
  auto* field = liquify_field();
  return field && field->add_origins(tiles);
}

bool Stroke::liquify(const core::PaintMixGpuDab& dab, const sk_sp<SkShader>& rasterized, const sk_sp<SkImage>& packed) {
  auto* field = liquify_field();
  if (!field) return false;
  const auto& rect = dab.rect;
  const int width = int(rect[2] - rect[0] + 1), height = int(rect[3] - rect[1] + 1);
  const auto coverage = packed ? packed : draw(coverage_, width, height, rasterized, kCoverage);
  if (!coverage) return false;
  paint_mix::LiquifyDab warp;
  warp.rect = rect;
  warp.center = dab.center;
  warp.axes = dab.axes;
  warp.travel = dab.travel;
  warp.tool = settings_.liquify_tool;
  warp.reverse = settings_.liquify_reverse;
  warp.strength = settings_.strength;
  const auto& m = dab.axes;
  warp.reach = core::paint_liquify_reach(std::sqrt(std::abs(m[0] * m[3] - m[1] * m[2])), std::hypot(dab.travel[0], dab.travel[1]));
  if (!field->warp(warp, coverage)) return false;
  for (const auto& part : parts(rect, kPageSize)) {
    auto [found, added] = liquify_pending_.try_emplace(part.cell, part.src);
    if (!added) found->second.join(part.src);
  }
  context_->flushAndSubmit(GrSyncCpu::kNo);
  return true;
}

void Stroke::flush_liquify() {
  if (liquify_pending_.empty()) return;
  const auto* field = liquify_field();
  for (const auto& [page, pixels] : liquify_pending_) {
    const std::int64_t ox = std::int64_t(page.x) * kPageSize, oy = std::int64_t(page.y) * kPageSize;
    const std::array<std::int64_t, 4> rect{ox + pixels.left(), oy + pixels.top(), ox + pixels.right() - 1, oy + pixels.bottom() - 1};
    if (const auto shader = field->result(rect)) deposit(rect, shader);
  }
  liquify_pending_.clear();
  context_->flushAndSubmit(GrSyncCpu::kNo);
}

// One feedback_dab of Paint mode with mixing, pass for pass.
bool Stroke::dab(const core::PaintMixGpuDab& dab) {
  const std::lock_guard lock(device_->mutex);
  // The brush holds nothing yet: Smudge's first dab moves no paint.
  if (settings_.smudge && !dab.picked_up) {
    pickup_origin_ = {dab.rect[0], dab.rect[1]};
    pickup_size_ = {int(dab.rect[2] - dab.rect[0] + 1), int(dab.rect[3] - dab.rect[1] + 1)};
    return true;
  }
  const auto& p = programs();
  const auto& rect = dab.rect;
  const int width = int(rect[2] - rect[0] + 1), height = int(rect[3] - rect[1] + 1);
  if (width <= 0 || height <= 0 || std::max(width, height) > context_->maxRenderTargetSize() ||
      (dab.shape ? !rasterizes_ : dab.coverage.size() != std::size_t(width) * std::size_t(height) * 4))
    return false;
  // The dab's coverage: rasterized on the GPU, or the CPU's.
  sk_sp<SkShader> rasterized;
  sk_sp<SkImage> packed, coverage;
  if (dab.shape) {
    if (!(rasterized = paint_mix::coverage_shader(context_, device_->images, *dab.shape, rect, selection_, selection_bounds_)))
      return false;
  } else {
    auto* surface = packed_.get(context_, width, height, kCoverage);
    if (!surface) return false;
    surface->writePixels(SkPixmap(info(width, height, kCoverage), dab.coverage.data(), std::size_t(width) * 8), 0, 0);
    packed = surface->makeImageSnapshot();
  }
  if (settings_.smudge) return smudge(dab, rasterized, packed);
  if (settings_.liquify) return liquify(dab, rasterized, packed);
  // Pooling dabs keep the pooled paint's luminance beside the coverage, as
  // pooling's first level needs it for every pixel.
  const auto rasterize = [&](const sk_sp<SkImage>& pooled) {
    if (!pooled && packed) {
      coverage = packed;
      return true;
    }
    auto shader = packed ? raw(packed) : rasterized;
    if (pooled) {
      SkRuntimeShaderBuilder builder(p.coverage_luminance);
      set_pigment_uniforms(builder);
      builder.child("coverage") = std::move(shader);
      builder.child("paint") = raw(pooled);
      shader = builder.makeShader();
    }
    return (coverage = draw(coverage_, width, height, std::move(shader), kCoverage)) != nullptr;
  };
  const auto canvas = window(canvas_, rect, width, height, false);
  const auto under = settings_.backdrop ? window(under_, rect, width, height, true) : nullptr;
  if (!canvas || (settings_.backdrop && !under)) return false;
  const auto seen = seen_of(canvas, under, width, height);
  if (!seen) return false;
  sk_sp<SkImage> held, mean, average, carried;
  sk_sp<SkShader> holding;  // the held paint as pickup and the deposit read it
  Grid grid;
  if (settings_.dull) {
    if (!rasterize(seen) || !(average = pool(seen, coverage, width, height))) return false;
    auto* target = carried_[carried_index_].get(context_, 1, 1, kWorking);
    if (!target) return false;
    if (!dab.picked_up) {
      SkPaint paint;
      paint.setBlendMode(SkBlendMode::kSrc);
      target->getCanvas()->drawImage(average, 0, 0, SkSamplingOptions(), &paint);
    }
    carried = target->makeImageSnapshot();
  } else {
    // Smear: the carried paint shifted along with the brush, over the canvas.
    const auto previous = pickup_[pickup_index_].surface && dab.picked_up ? pickup_[pickup_index_].surface->makeImageSnapshot() : nullptr;
    SkRuntimeShaderBuilder builder(p.held);
    carried_uniforms(builder, dab);
    builder.child("seen") = raw(seen);
    builder.child("pickup") = raw(previous);
    holding = builder.makeShader();
    // Only Mix Blur and Softening read the held paint around a pixel: without
    // them pickup and the deposit choose it per pixel themselves.
    if (dab.blur_sigma > 0 || settings_.softening > 0) {
      if (!(held = draw(held_, width, height, holding))) return false;
      holding = raw(held);
    }
    if (!rasterize(settings_.softening > 0 ? held : nullptr)) return false;
    if (dab.blur_sigma > 0 && !(grid = blur(held, rect, dab.blur_sigma)).image) return false;
    if (settings_.softening > 0 && !(mean = pool(held, coverage, width, height))) return false;
    // The brush picks up the canvas it passes over, in the same dab.
    SkRuntimeShaderBuilder pick(p.pickup);
    set_pigment_uniforms(pick);
    carried_uniforms(pick, dab);
    pick.child("seen") = raw(seen);
    pick.child("held") = holding;
    pick.uniform("pickupAmount") = dab.pickup;
    if (!draw(pickup_[pickup_index_ ^ 1], width, height, pick.makeShader())) return false;
  }
  SkRuntimeShaderBuilder builder(p.paint);
  set_pigment_uniforms(builder);
  layer_uniforms(builder);
  builder.child("canvas") = raw(canvas);
  builder.child("seen") = raw(seen);
  builder.child("under") = raw(under);
  builder.child("coverage") = raw(coverage);
  builder.child("held") = holding ? holding : raw(nullptr);
  builder.child("grid") = raw(grid.image);
  builder.child("mean") = raw(mean);
  builder.child("carried") = raw(carried);
  const auto& source = settings_.source;
  builder.uniform("fresh") = SkV4{source[0], source[1], source[2], source[3]};
  builder.uniform("freshAmount") = dab.fresh;
  builder.uniform("softening") = settings_.softening;
  builder.uniform("strength") = settings_.strength;
  builder.uniform("travel") = dab.step;
  builder.uniform("continuing") = dab.continuing ? 1.F : 0.F;
  builder.uniform("dull") = settings_.dull ? 1.F : 0.F;
  builder.uniform("blurring") = grid.image ? 1.F : 0.F;
  builder.uniform("backdrop") = settings_.backdrop ? 1.F : 0.F;
  builder.uniform("origin") = SkV2{float(rect[0]), float(rect[1])};
  builder.uniform("factor") = grid.factor;
  builder.uniform("gridCell") = grid.cell;
  builder.uniform("gridHalo") = grid.halo;
  builder.uniform("fieldSize") = grid.size;
  deposit(rect, builder.makeShader());
  if (settings_.dull) {
    // The brush's color takes up what it passed over (after the first dab).
    if (dab.picked_up) {
      SkRuntimeShaderBuilder mix(p.mix);
      set_pigment_uniforms(mix);
      mix.child("first") = raw(carried);
      mix.child("second") = raw(average);
      mix.uniform("amount") = dab.pickup;
      carried.reset();
      if (!draw(carried_[carried_index_ ^ 1], 1, 1, mix.makeShader())) return false;
      carried_index_ ^= 1;
    }
  } else {
    pickup_index_ ^= 1;
    pickup_origin_ = {rect[0], rect[1]};
    pickup_size_ = {width, height};
  }
  context_->flushAndSubmit(GrSyncCpu::kNo);
  return true;
}

// Rects of resident tiles packed into one strip from `first` on, as many as fit:
// a publication reads many tiles, and every read costs a submission and a wait.
// Rects fill shelves a tile wide, so narrow ones sit side by side.
template <class Item>
bool Stroke::stack(std::span<const Item> items, std::size_t first, Strip& strip) const {
  const int limit = context_->maxRenderTargetSize();
  strip.offsets.clear();
  strip.width = strip.height = 0;
  int x = 0, y = 0, shelf = 0;
  for (strip.last = first; strip.last < items.size(); ++strip.last) {
    const auto& r = items[strip.last];
    const int columns = r.rect[2] - r.rect[0] + 1, rows = r.rect[3] - r.rect[1] + 1;
    if (columns <= 0 || rows <= 0) { strip.offsets.push_back({-1, 0}); continue; }
    if (!tiles_.contains(r.key)) return false;
    if (x + columns > kPaintTileSize) {
      y += shelf;
      x = shelf = 0;
    }
    if (y + rows > limit && y + shelf > 0) break;
    strip.offsets.push_back({x, y});
    x += columns;
    shelf = std::max(shelf, rows);
    strip.width = std::max(strip.width, x);
    strip.height = std::max(strip.height, y + rows);
  }
  // Binned sizes: Skia then reuses its transfer buffers instead of allocating
  // one per publication.
  if (strip.height > 0) {
    strip.width = std::min(kPaintTileSize, (strip.width + 63) / 64 * 64);
    strip.height = std::min(limit, (strip.height + 31) / 32 * 32);
  }
  return true;
}

// A synchronous read reuses its transfer buffer (an asynchronous one never
// does); publication waits on the stroke worker, never on the UI thread.
const std::uint8_t* Stroke::read_strip(SkSurface* surface, const Strip& strip, SkColorType type) {
  const auto row_bytes = std::size_t(strip.width) * std::size_t(SkColorTypeBytesPerPixel(type));
  readback_pixels_.resize(std::size_t(strip.height) * row_bytes);
  if (!surface->readPixels(SkPixmap(info(strip.width, strip.height, type), readback_pixels_.data(), row_bytes), 0, 0))
    return nullptr;
  return readback_pixels_.data();
}

std::vector<std::shared_ptr<const core::PaintTileGpuPixels>> Stroke::show(std::span<const Show> tiles) {
  const auto trace_start = std::chrono::steady_clock::now();
  const std::lock_guard lock(device_->mutex);
  if (!display_) return {};
  flush_liquify();
  for (const auto& t : tiles) display_->changed(t.key, t.rect);
  if (!display_->update(pages_)) return {};
  std::vector<std::shared_ptr<const core::PaintTileGpuPixels>> pixels;
  pixels.reserve(tiles.size());
  for (const auto& t : tiles) pixels.push_back(display_->pixels(t.key));
  VECTO_PAINT_TRACE("gpu show: %zu rects, %.1f ms (lock, dab GPU drain and copy)", tiles.size(), core::paint_trace_since(trace_start));
  return pixels;
}

bool Stroke::read(std::span<const Read> reads) {
  const std::lock_guard lock(device_->mutex);
  flush_liquify();
  Strip stack;
  for (std::size_t first = 0; first < reads.size(); first = stack.last) {
    if (!this->stack(reads, first, stack)) return false;
    if (stack.height == 0) continue;
    auto* strip = readback_.get(context_, stack.width, stack.height, kWorking);
    if (!strip) return false;
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    for (std::size_t i = first; i < stack.last; ++i) {
      const auto& r = reads[i];
      const auto at = stack.offsets[i - first];
      if (at.x() < 0) continue;
      const auto src = SkRect::MakeLTRB(float(r.rect[0]), float(r.rect[1]), float(r.rect[2] + 1), float(r.rect[3] + 1));
      const auto dst = SkRect::MakeXYWH(float(at.x()), float(at.y()), src.width(), src.height());
      const auto& tile = tiles_.at(r.key);
      strip->getCanvas()->drawImageRect(tile.page->makeImageSnapshot(), src.makeOffset(float(tile.slot.x()), float(tile.slot.y())), dst,
                                        SkSamplingOptions(), &paint, SkCanvas::kStrict_SrcRectConstraint);
    }
    const auto* bytes = read_strip(strip, stack, kWorking);
    if (!bytes) return false;
    struct Row { std::size_t read; int y; };
    std::vector<Row> rows;
    for (std::size_t i = first; i < stack.last; ++i)
      if (stack.offsets[i - first].x() >= 0)
        for (int y = reads[i].rect[1]; y <= reads[i].rect[3]; ++y) rows.push_back({i, y});
    core::parallel_work(rows.size(), rows.size() * kPaintTileSize * 4, [&](std::size_t k) {
      const auto& [i, y] = rows[k];
      const auto& r = reads[i];
      const auto at = stack.offsets[i - first];
      const auto* row = reinterpret_cast<const std::uint16_t*>(bytes) +
                        (std::size_t(at.y() + y - r.rect[1]) * std::size_t(stack.width) + std::size_t(at.x())) * 4;
      auto* out = r.working + (std::size_t(y) * kPaintTileSize + std::size_t(r.rect[0])) * 4;
      for (std::size_t c = 0, count = std::size_t(r.rect[2] - r.rect[0] + 1) * 4; c < count; ++c) out[c] = core::half_to_unorm16(row[c]);
    });
  }
  return true;
}

// The GPU encodes the layer's pixels itself: publication reads back finished
// tile bytes, half as many for 8-bit layers, and only copies them.
bool Stroke::publish(std::span<const Publish> tiles) {
  const auto trace_start = std::chrono::steady_clock::now();
  const std::lock_guard lock(device_->mutex);
  const double trace_lock = core::paint_trace_since(trace_start);
  flush_liquify();
  // TEMPORARY trace: the GPU work queued by this batch's dabs, finished apart from the readback.
  if (core::paint_trace_on()) context_->flushAndSubmit(GrSyncCpu::kYes);
  const double trace_drain = core::paint_trace_since(trace_start) - trace_lock;
  double trace_read = 0, trace_copy = 0;
  std::size_t trace_pixels = 0;
  const bool bytes8 = settings_.format == core::PaintPixelFormat::rgba8;
  const auto type = bytes8 ? kRGBA_8888_SkColorType : kWorking;
  const auto pixel_bytes = std::size_t(SkColorTypeBytesPerPixel(type));
  Strip stack;
  for (std::size_t first = 0; first < tiles.size(); first = stack.last) {
    if (!this->stack(tiles, first, stack)) return false;
    if (stack.height == 0) continue;
    auto* strip = published_.get(context_, stack.width, stack.height, type);
    if (!strip) return false;
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    for (std::size_t i = first; i < stack.last; ++i) {
      const auto& t = tiles[i];
      const auto at = stack.offsets[i - first];
      if (at.x() < 0) continue;
      const auto& tile = tiles_.at(t.key);
      SkRuntimeShaderBuilder builder(programs().publish);
      builder.child("working") = raw(tile.page->makeImageSnapshot());
      builder.uniform("slot") = SkV2{float(tile.slot.x()), float(tile.slot.y())};
      builder.child("original") = raw(tile.original);
      builder.child("before") = raw(tile.before);
      builder.uniform("bytes8") = bytes8 ? 1.F : 0.F;
      builder.uniform("unit") = 1.F / 65535.F;  // the stroke's 16-bit working unit
      // Strip pixels map to tile pixels, so dithering follows the tile position.
      const auto dst = SkRect::MakeXYWH(float(at.x()), float(at.y()), float(t.rect[2] - t.rect[0] + 1), float(t.rect[3] - t.rect[1] + 1));
      const auto local = SkMatrix::Translate(float(at.x() - t.rect[0]), float(at.y() - t.rect[1]));
      paint.setShader(builder.makeShader(&local));
      strip->getCanvas()->drawRect(dst, paint);
    }
    const auto trace_read_start = std::chrono::steady_clock::now();
    const auto* bytes = read_strip(strip, stack, type);
    trace_read += core::paint_trace_since(trace_read_start);
    trace_pixels += std::size_t(stack.width) * std::size_t(stack.height);
    if (!bytes) return false;
    const auto trace_copy_start = std::chrono::steady_clock::now();
    // Copies only: a task per tile.
    core::parallel_work(stack.last - first, std::size_t(stack.width) * std::size_t(stack.height), [&](std::size_t k) {
      const auto& t = tiles[first + k];
      const auto at = stack.offsets[k];
      if (at.x() < 0) return;
      for (int y = t.rect[1]; y <= t.rect[3]; ++y) {
        const auto* row = bytes + (std::size_t(at.y() + y - t.rect[1]) * std::size_t(stack.width) + std::size_t(at.x())) * pixel_bytes;
        t.tile->set_bytes(std::size_t(y) * kPaintTileSize + std::size_t(t.rect[0]), {row, std::size_t(t.rect[2] - t.rect[0] + 1) * pixel_bytes});
      }
    });
    trace_copy += core::paint_trace_since(trace_copy_start);
  }
  VECTO_PAINT_TRACE("gpu publish: %zu rects, lock %.1f ms, dab GPU drain %.1f ms, encode+readback %.1f ms (%.2f Mpx), copies %.1f ms",
                    tiles.size(), trace_lock, trace_drain, trace_read, double(trace_pixels) / 1e6, trace_copy);
  return true;
}

bool Device::warm() {
  constexpr int kSize = 300;
  core::PaintMixGpuSettings settings;
  settings.source = {.1F, .3F, .9F, 1};
  for (int pass = 0; pass < 5; ++pass) {
    settings.smudge = pass == 3;
    // Liquify with its own session, on the same tiles.
    if (pass == 4) settings.liquify = std::make_shared<core::PaintLiquifySession>();
    settings.dull = pass == 1;
    settings.backdrop = pass < 2;
    // Without Mix Blur and Softening the deposit reads the held paint inline.
    const bool plain = pass == 2;
    settings.softening = plain ? 0 : .1F;
    // Both layer formats publish once.
    settings.format = settings.dull ? core::PaintPixelFormat::rgba16f : core::PaintPixelFormat::rgba8;
    Stroke stroke(shared_from_this(), settings);
    core::PaintMixGpuDab dab;
    dab.rect = {0, 0, kSize - 1, kSize - 1};
    dab.coverage.assign(std::size_t(kSize * kSize * 4), core::float_to_half(.5F));
    // Tiles with pixels, a pre-stroke tile and a backdrop, as strokes upload them.
    const std::vector<std::uint16_t> blank(core::kPaintTilePixels * 4);
    const core::PaintTile before(settings.format);
    const Stroke::Upload upload{blank.data(), nullptr, &before, settings.backdrop ? blank.data() : nullptr};
    for (std::int32_t ty = 0; ty < 2; ++ty)
      for (std::int32_t tx = 0; tx < 2; ++tx)
        if (!stroke.upload({tx, ty}, tx == 0 && ty == 0 ? upload : Stroke::Upload{})) return false;
    dab.fresh = .5F;
    dab.pickup = .3F;
    dab.blur_sigma = plain ? 0.F : 4.F;
    if (!stroke.dab(dab)) return false;
    // Mix Blur under 4 pixels skips its downsampling pass.
    dab.blur_sigma = plain ? 0.F : 1.F;
    dab.picked_up = dab.continuing = true;
    // Smudge reads behind the dab, which must stay on the tiles uploaded above.
    dab.shift = settings.smudge ? std::array<std::int64_t, 2>{-1, -1} : std::array<std::int64_t, 2>{1, 1};
    dab.travel = {1, 1};
    std::vector<std::uint16_t> pixels(core::kPaintTilePixels * 4);
    const Stroke::Read read{{0, 0}, {0, 0, 7, 7}, pixels.data()};
    core::PaintTile tile(settings.format);
    const Stroke::Publish published{{0, 0}, {0, 0, 7, 7}, &tile};
    if (!stroke.dab(dab) || !stroke.read({&read, 1}) || !stroke.publish({&published, 1})) return false;
    // Rasterized coverage: every sampler is bound for every dab, so one dab
    // prepares its pipeline. Strokes keep the CPU's coverage without it.
    if (stroke.rasterizes()) {
      auto& shape = dab.shape.emplace();
      shape.center = {kSize / 2., kSize / 2.};
      shape.inverse = {.01F, 0, 0, .01F};
      shape.quadratic = {1e-4F, 0, 1e-4F};
      shape.textured = true;
      dab.coverage.clear();
      if (!stroke.dab(dab) || !stroke.read({&read, 1})) {
        const std::lock_guard lock(mutex);
        rasterizes = false;
      }
    }
  }
  return true;
}

}  // namespace

std::shared_ptr<core::PaintMixGpu> paint_mix_gpu() {
  // Never destroyed: strokes may outlive any owner, and Vulkan teardown during
  // static destruction is unordered.
  static auto* device = new std::shared_ptr<Device>(std::make_shared<Device>());
  return *device;
}

}  // namespace vecto::renderer
