#include "skia_paint_mix_display.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/GpuTypes.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "linux/linux_vulkan_devices.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace vecto::renderer::paint_mix {
namespace {

using core::kPaintTileSize;
using core::PaintTileKey;
constexpr int kPageSize = kPaintTileSize * Display::kPageTiles;

std::int32_t floor_div(std::int32_t value, std::int32_t divisor) noexcept {
  return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}
PaintTileKey page_of(PaintTileKey key) noexcept {
  return {floor_div(key.x, Display::kPageTiles), floor_div(key.y, Display::kPageTiles)};
}
SkIPoint cell_of(PaintTileKey key) noexcept {
  const auto page = page_of(key);
  return {(key.x - page.x * Display::kPageTiles) * kPaintTileSize, (key.y - page.y * Display::kPageTiles) * kPaintTileSize};
}

const void* device_of(const GrDirectContext& context) {
  if (const auto devices = find_vulkan_devices(context)) return devices->device;
  return nullptr;
}

struct Pixels final : core::PaintTileGpuPixels {
  Pixels(std::shared_ptr<Display> owner, PaintTileKey tile) : display(std::move(owner)), key(tile) {}
  std::shared_ptr<Display> display;
  PaintTileKey key;
};

// One atlas slot pixel from the copy's linear premultiplied halves: the mean
// of its 2^lod block, as the atlas stores it (8-bit layers: sRGB encoded,
// then premultiplied), like the CPU's conversion of the bytes.
constexpr const char* kSlotProgram = R"(
uniform shader source;
uniform float2 base;    // copy pixel of slot pixel 0's block, less n per slot pixel
uniform float n;        // tile pixels per slot pixel
uniform float encode8;
float3 encode(float3 c) { return mix(c * 12.92, 1.055 * pow(c, float3(1 / 2.4)) - 0.055, step(0.0031308, c)); }
half4 main(float2 p) {
  float2 q = floor(p) * n + base + 0.5;
  float4 sum = float4(0);
  for (int y = 0; y < 32; ++y) {
    if (float(y) >= n) break;
    for (int x = 0; x < 32; ++x) {
      if (float(x) >= n) break;
      float4 w = source.eval(q + float2(float(x), float(y)));
      if (encode8 > 0) {
        float a = clamp(w.a, 0, 1);
        w = a > 0 ? float4(encode(clamp(w.rgb / a, 0, 1)) * a, a) : float4(0);
      }
      sum += w;
    }
  }
  return half4(sum / (n * n));
}
)";

const SkRuntimeEffect* slot_program() {
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString(kSlotProgram)).effect;
  return effect.get();
}

// Per canvas context: the copies its recorded slot draws read (released once
// the GPU has run them) and the copies' pages wrapped for it. Wrappers are
// made and dropped only by calls with their own context.
struct Reader {
  GrDirectContext::DirectContextID context;
  std::vector<std::pair<std::shared_ptr<Display>, int>> reads;
  struct Wrapped { std::weak_ptr<Display> display; int copy; PaintTileKey page; sk_sp<SkImage> image; };
  std::vector<Wrapped> images;
};
std::mutex readers_mutex;
std::vector<Reader> readers;

Reader& reader_of(const GrDirectContext& context) {
  const auto id = context.directContextID();
  for (auto& reader : readers)
    if (reader.context == id) return reader;
  return readers.emplace_back(Reader{id, {}, {}});
}

struct Read { sk_sp<SkImage> image; SkIPoint cell; };
std::optional<Read> read(GrDirectContext& context, const Pixels& pixels) {
  const auto source = pixels.display->acquire(context, pixels.key);
  if (!source) return std::nullopt;
  const std::lock_guard lock(readers_mutex);
  auto& reader = reader_of(context);
  reader.reads.emplace_back(pixels.display, source->copy);
  const auto page = page_of(pixels.key);
  const auto same = [&](const Reader::Wrapped& w) {
    return w.copy == source->copy && w.page == page && !w.display.owner_before(pixels.display) &&
           !pixels.display.owner_before(w.display);
  };
  auto found = std::ranges::find_if(reader.images, same);
  if (found == reader.images.end()) {
    auto image = SkImages::BorrowTextureFrom(&context, source->texture, kTopLeft_GrSurfaceOrigin, kRGBA_F16_SkColorType,
                                             kPremul_SkAlphaType, nullptr);
    if (!image) return std::nullopt;
    found = reader.images.insert(reader.images.end(), {pixels.display, source->copy, page, std::move(image)});
  }
  return Read{found->image, source->cell};
}

}  // namespace

Display::Display(GrDirectContext* mixer, const void* device, std::mutex& context_mutex)
    : mixer_(mixer), device_(device), context_mutex_(context_mutex) {}

Display::~Display() {
  // retire() or the last release() normally freed the copies already.
  if (copies_[0].pages.empty() && copies_[1].pages.empty()) return;
  const std::lock_guard lock(context_mutex_);
  free_copies();
}

void Display::changed(PaintTileKey key, const std::array<int, 4>& rect) {
  for (auto& copy : copies_) {
    auto [missing, fresh] = copy.missing.try_emplace(key, rect);
    if (fresh) continue;
    auto& r = missing->second;
    r = {std::min(r[0], rect[0]), std::min(r[1], rect[1]), std::max(r[2], rect[2]), std::max(r[3], rect[3])};
  }
}

bool Display::update(const std::map<PaintTileKey, sk_sp<SkSurface>>& pages) {
  int target = 0;
  {
    const std::lock_guard lock(mutex_);
    target = newest_ == 0 ? 1 : 0;
    if (copies_[target].readers > 0) return false;
  }
  // No canvas reads this copy (only the newest one, which this is not).
  auto& copy = copies_[target];
  std::map<PaintTileKey, sk_sp<SkImage>> snapshots;
  SkPaint paint;
  paint.setBlendMode(SkBlendMode::kSrc);
  for (const auto& [key, rect] : copy.missing) {
    const auto page_key = page_of(key);
    const auto working = pages.find(page_key);
    if (working == pages.end()) continue;
    auto& page = copy.pages[page_key];
    if (!page.first) {
      // Top-left like the canvas's wrap of it (acquire); Ganesh's default is bottom-left.
      page.first = SkSurfaces::RenderTarget(mixer_, skgpu::Budgeted::kNo,
                                            SkImageInfo::Make(kPageSize, kPageSize, kRGBA_F16_SkColorType, kPremul_SkAlphaType),
                                            0, kTopLeft_GrSurfaceOrigin, nullptr);
      if (page.first) page.second = SkSurfaces::GetBackendTexture(page.first.get(), SkSurfaces::BackendHandleAccess::kFlushRead);
      if (!page.first || !page.second.isValid()) {
        copy.pages.erase(page_key);
        return false;
      }
    }
    auto& snapshot = snapshots[page_key];
    if (!snapshot) snapshot = working->second->makeImageSnapshot();
    const auto cell = cell_of(key);
    const auto area = SkRect::MakeLTRB(float(cell.x() + rect[0]), float(cell.y() + rect[1]), float(cell.x() + rect[2] + 1),
                                       float(cell.y() + rect[3] + 1));
    page.first->getCanvas()->drawImageRect(snapshot, area, area, SkSamplingOptions(), &paint, SkCanvas::kStrict_SrcRectConstraint);
  }
  copy.missing.clear();
  snapshots.clear();  // so the next dab writes the working pages without a copy
  // A canvas reads the copy only once the GPU wrote it.
  mixer_->flushAndSubmit(GrSyncCpu::kYes);
  const std::lock_guard lock(mutex_);
  newest_ = target;
  return true;
}

std::shared_ptr<const core::PaintTileGpuPixels> Display::pixels(PaintTileKey key) {
  return std::make_shared<Pixels>(shared_from_this(), key);
}

void Display::retire() {
  {
    const std::lock_guard lock(mutex_);
    retired_ = true;
    if (copies_[0].readers > 0 || copies_[1].readers > 0) return;
  }
  free_copies();
}

std::optional<Display::Source> Display::acquire(const GrDirectContext& context, PaintTileKey key) {
  if (!device_ || device_of(context) != device_) return std::nullopt;
  const std::lock_guard lock(mutex_);
  if (retired_ || newest_ < 0) return std::nullopt;
  auto& copy = copies_[std::size_t(newest_)];
  const auto page = copy.pages.find(page_of(key));
  if (page == copy.pages.end()) return std::nullopt;
  ++copy.readers;
  return Source{page->second.second, cell_of(key), newest_};
}

void Display::release(int copy) {
  bool unread = false;
  {
    const std::lock_guard lock(mutex_);
    --copies_[std::size_t(copy)].readers;
    unread = retired_ && copies_[0].readers == 0 && copies_[1].readers == 0;
  }
  if (!unread) return;
  const std::lock_guard lock(context_mutex_);
  free_copies();
}

bool Display::retired() {
  const std::lock_guard lock(mutex_);
  return retired_;
}

void Display::free_copies() {
  for (auto& copy : copies_) {
    copy.pages.clear();
    copy.missing.clear();
  }
}

bool draw_gpu_pixels(GrDirectContext& context, SkSurface& page, SkIPoint origin, int lod, core::PaintPixelFormat format,
                     const core::PaintTile& tile, const std::array<std::shared_ptr<const core::PaintTile>, 8>& neighbours,
                     const std::optional<std::array<int, 4>>& rect) {
  const auto* effect = slot_program();
  if (!effect) return false;
  const int side = kPaintTileSize >> lod, n = 1 << lod;
  bool drew = false;
  // Slot pixels [x0, x1] x [y0, y1] (inclusive) from the cell at (dx, dy).
  const auto draw = [&](const core::PaintTile* cell_tile, int dx, int dy, int x0, int y0, int x1, int y1) {
    const auto* pixels = cell_tile ? dynamic_cast<const Pixels*>(cell_tile->revision().gpu.get()) : nullptr;
    if (!pixels) return;
    const auto source = read(context, *pixels);
    if (!source) return;
    SkRuntimeShaderBuilder builder(sk_ref_sp(effect));
    builder.child("source") = source->image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions());
    builder.uniform("base") = SkV2{float(source->cell.x() - (origin.x() + 1 + dx * side) * n),
                                   float(source->cell.y() - (origin.y() + 1 + dy * side) * n)};
    builder.uniform("n") = float(n);
    builder.uniform("encode8") = format == core::PaintPixelFormat::rgba8 ? 1.F : 0.F;
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setShader(builder.makeShader());
    page.getCanvas()->drawRect(SkRect::MakeLTRB(float(x0), float(y0), float(x1 + 1), float(y1 + 1)), paint);
    drew = true;
  };
  const int left = origin.x() + 1, top = origin.y() + 1;
  if (rect) draw(&tile, 0, 0, left + (*rect)[0], top + (*rect)[1], left + (*rect)[2], top + (*rect)[3]);
  else draw(&tile, 0, 0, left, top, left + side - 1, top + side - 1);
  // The halo: each neighbour's facing edge, corner or row.
  constexpr std::array<std::array<int, 2>, 8> kOffsets{{{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};
  const auto span = [&](int d, int first) { return d < 0 ? std::pair{first - 1, first - 1}
                                                   : d == 0 ? std::pair{first, first + side - 1} : std::pair{first + side, first + side}; };
  for (std::size_t i = 0; i < 8; ++i) {
    const auto [dx, dy] = kOffsets[i];
    const auto [x0, x1] = span(dx, left);
    const auto [y0, y1] = span(dy, top);
    draw(neighbours[i].get(), dx, dy, x0, y0, x1, y1);
  }
  return drew;
}

void submit_gpu_pixels(GrDirectContext& context) {
  std::vector<std::pair<std::shared_ptr<Display>, int>> reads;
  {
    const std::lock_guard lock(readers_mutex);
    auto& reader = reader_of(context);
    reads = std::exchange(reader.reads, {});
    // Wrappers of ended strokes go before the mixer frees their pages.
    std::erase_if(reader.images, [](const Reader::Wrapped& w) {
      const auto display = w.display.lock();
      return !display || display->retired();
    });
  }
  if (reads.empty()) return;
  GrFlushInfo info;
  info.fFinishedContext = new std::vector<std::pair<std::shared_ptr<Display>, int>>(std::move(reads));
  info.fFinishedProc = [](GrGpuFinishedContext finished) {
    const std::unique_ptr<std::vector<std::pair<std::shared_ptr<Display>, int>>> done(
        static_cast<std::vector<std::pair<std::shared_ptr<Display>, int>>*>(finished));
    for (const auto& [display, copy] : *done) display->release(copy);
  };
  (void)context.flush(info);
  (void)context.submit();
  // Releases copies whose earlier reads have finished.
  context.checkAsyncWorkCompletion();
}

}  // namespace vecto::renderer::paint_mix
