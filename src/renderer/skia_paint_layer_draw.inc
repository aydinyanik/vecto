// Paint Layer tile drawing; included by skia_image_draw.cpp at file scope.
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/work_pool.hpp"
#include "skia_paint_mix_display.hpp"
#include "skia_resampling.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <memory>
#include <tuple>
#include <string>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {

constexpr int kHaloSize = core::kPaintTileSize + 2;

// Atlas pages hold many tiles' GPU copies in one texture. Allocating a texture per
// tile made first touch of a large dab allocate dozens of textures in one frame;
// a page is allocated ahead, during an ordinary frame, before its slots are needed.
// Pages are not mipmapped: writing mipmapped textures made the GPU regenerate
// the mip chains every frame. Levels of detail use their own pages instead.
struct AtlasPage {
  const void* context{};
  core::PaintPixelFormat format{core::PaintPixelFormat::rgba8};
  int lod{};
  int slot_side{};  // haloed tile side at this level
  int columns{};
  sk_sp<SkSurface> surface;
  sk_sp<SkImage> image;  // snapshot for drawing; dropped before writes
  std::vector<int> free_slots;
  std::size_t bytes{};
};

// One resident tile with a one-pixel halo copied from its eight neighbours, so
// linear filtering across tile edges matches a single image. On GPU canvases
// the tile owns a slot in an atlas page that strokes update in place: only each
// published revision's changed rectangle is converted and written. CPU canvases
// keep raster images.
struct ResidentTile {
  std::weak_ptr<const core::PaintTile> source;  // content the slot holds
  std::uint64_t revision{};
  std::array<std::weak_ptr<const core::PaintTile>, 8> neighbours;
  std::vector<std::uint8_t> ring;  // halo pixels the slot holds (surface format)
  int lod{-1};                     // the slot holds 1 pixel per 2^lod tile pixels
  core::PaintPixelFormat format{core::PaintPixelFormat::rgba8};
  const void* context{};
  AtlasPage* page{};  // GPU: the slot's page
  int slot{-1};
  sk_sp<SkImage> image;  // CPU canvases
  std::size_t bytes{};
  std::uint64_t sequence{};
};
using TileCacheKey = std::pair<std::string, core::PaintTileKey>;  // layer, tile
struct TileCache {
  std::map<TileCacheKey, ResidentTile> entries;
  std::vector<std::unique_ptr<AtlasPage>> pages;
  std::map<std::string, int> layer_lod;  // level each layer converges to (with hysteresis)
  std::size_t bytes{};
  std::uint64_t sequence{};
};
TileCache& tile_cache() { return render_caches().get<TileCache>(); }

// About 1.5k pixels square: 36 full-resolution tiles per page.
constexpr int kAtlasSide = 1548;
// A page is allocated ahead once fewer slots than this remain free.
constexpr std::size_t kReserveSlots = 12;

SkImageInfo surface_info(core::PaintPixelFormat format, int width, int height);
std::size_t pixel_bytes(core::PaintPixelFormat format) noexcept;

std::size_t free_slots(const TileCache& cache, const void* context, core::PaintPixelFormat format, int lod) {
  std::size_t count = 0;
  for (const auto& page : cache.pages)
    if (page->context == context && page->format == format && page->lod == lod) count += page->free_slots.size();
  return count;
}

AtlasPage* allocate_page(TileCache& cache, GrRecordingContext* context, core::PaintPixelFormat format, int lod) {
  const int slot_side = (core::kPaintTileSize >> lod) + 2;
  const int columns = std::max(1, kAtlasSide / slot_side), side = columns * slot_side;
  auto surface = SkSurfaces::RenderTarget(context, skgpu::Budgeted::kNo, surface_info(format, side, side), 0,
                                          kTopLeft_GrSurfaceOrigin, nullptr);
  if (!surface) return nullptr;
  auto page = std::make_unique<AtlasPage>();
  page->context = context;
  page->format = format;
  page->lod = lod;
  page->slot_side = slot_side;
  page->columns = columns;
  page->surface = std::move(surface);
  page->bytes = std::size_t(side) * std::size_t(side) * pixel_bytes(format);
  for (int slot = columns * columns - 1; slot >= 0; --slot) page->free_slots.push_back(slot);
  cache.pages.push_back(std::move(page));
  return cache.pages.back().get();
}

bool acquire_slot(TileCache& cache, ResidentTile& entry, GrRecordingContext* context, core::PaintPixelFormat format, int lod) {
  AtlasPage* chosen = nullptr;
  for (const auto& page : cache.pages)
    if (page->context == context && page->format == format && page->lod == lod && !page->free_slots.empty()) {
      chosen = page.get();
      break;
    }
  if (!chosen) chosen = allocate_page(cache, context, format, lod);
  if (!chosen) return false;
  entry.page = chosen;
  entry.slot = chosen->free_slots.back();
  chosen->free_slots.pop_back();
  return true;
}

void release_slot(ResidentTile& entry) {
  if (entry.page) entry.page->free_slots.push_back(entry.slot);
  entry.page = nullptr;
  entry.slot = -1;
}

SkIPoint slot_origin(const AtlasPage& page, int slot) {
  return {(slot % page.columns) * page.slot_side, (slot / page.columns) * page.slot_side};
}

constexpr std::array<std::array<int, 2>, 8> kNeighbourOffsets{{
    {-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};

std::shared_ptr<const core::PaintTile> tile_at(const core::PaintTileMap& tiles, core::PaintTileKey key) {
  const auto found = tiles.find(key);
  return found == tiles.end() ? nullptr : found->second;
}

// The halo ring in image order: top row, bottom row (kHaloSize pixels each),
// then the left and right columns between them (kPaintTileSize pixels each).
std::vector<std::uint8_t> halo_ring(const std::array<std::shared_ptr<const core::PaintTile>, 8>& neighbours,
                                    std::size_t pixel) {
  constexpr int n = core::kPaintTileSize, last = n - 1;
  std::vector<std::uint8_t> ring(std::size_t(2 * kHaloSize + 2 * n) * pixel, 0);
  const auto copy = [&](const core::PaintTile* tile, int sx, int sy, std::size_t at, int count, bool column) {
    if (!tile) return;
    const auto& source = tile->bytes();
    for (int i = 0; i < count; ++i) {
      const auto x = std::size_t(sx + (column ? 0 : i)), y = std::size_t(sy + (column ? i : 0));
      std::memcpy(ring.data() + (at + std::size_t(i)) * pixel, source.data() + (y * n + x) * pixel, pixel);
    }
  };
  copy(neighbours[0].get(), last, last, 0, 1, false);
  copy(neighbours[1].get(), 0, last, 1, n, false);
  copy(neighbours[2].get(), 0, last, kHaloSize - 1, 1, false);
  copy(neighbours[5].get(), last, 0, kHaloSize, 1, false);
  copy(neighbours[6].get(), 0, 0, kHaloSize + 1, n, false);
  copy(neighbours[7].get(), 0, 0, 2 * kHaloSize - 1, 1, false);
  copy(neighbours[3].get(), last, 0, 2 * kHaloSize, n, true);
  copy(neighbours[4].get(), 0, 0, 2 * kHaloSize + n, n, true);
  return ring;
}

sk_sp<SkImage> haloed_image(const core::PaintTile& center, const std::vector<std::uint8_t>& ring) {
  constexpr int n = core::kPaintTileSize;
  const bool wide = center.format() == core::PaintPixelFormat::rgba16f;
  const std::size_t pixel = wide ? 8 : 4, stride = std::size_t(kHaloSize) * pixel;
  // Build directly in the image's own storage: no intermediate copy per upload.
  auto data = SkData::MakeUninitialized(stride * kHaloSize);
  auto* pixels = static_cast<std::uint8_t*>(data->writable_data());
  const auto& source = center.bytes();
  for (int row = 0; row < n; ++row) {
    auto* line = pixels + std::size_t(row + 1) * stride;
    std::memcpy(line + pixel, source.data() + std::size_t(row) * n * pixel, std::size_t(n) * pixel);
    std::memcpy(line, ring.data() + (std::size_t(2 * kHaloSize) + std::size_t(row)) * pixel, pixel);
    std::memcpy(line + std::size_t(n + 1) * pixel,
                ring.data() + (std::size_t(2 * kHaloSize + n) + std::size_t(row)) * pixel, pixel);
  }
  std::memcpy(pixels, ring.data(), stride);
  std::memcpy(pixels + std::size_t(n + 1) * stride, ring.data() + stride, stride);
  // rgba8 is straight sRGB; the draw paint decodes it to the linear working space.
  const auto info = SkImageInfo::Make(kHaloSize, kHaloSize,
      wide ? kRGBA_F16_SkColorType : kRGBA_8888_SkColorType,
      wide ? kPremul_SkAlphaType : kUnpremul_SkAlphaType);
  return SkImages::RasterFromData(info, std::move(data), stride);
}

std::array<std::shared_ptr<const core::PaintTile>, 8> neighbours_of(const core::PaintTileMap& tiles,
                                                                    core::PaintTileKey key) {
  std::array<std::shared_ptr<const core::PaintTile>, 8> neighbours;
  for (std::size_t i = 0; i < 8; ++i)
    neighbours[i] = tile_at(tiles, {key.x + kNeighbourOffsets[i][0], key.y + kNeighbourOffsets[i][1]});
  return neighbours;
}

std::size_t pixel_bytes(core::PaintPixelFormat format) noexcept {
  return format == core::PaintPixelFormat::rgba16f ? 8 : 4;
}

SkImageInfo surface_info(core::PaintPixelFormat format, int width, int height) {
  // rgba8 stores straight sRGB; the surface holds it premultiplied (still sRGB
  // encoded) and the draw paint decodes it to the linear working space.
  return SkImageInfo::Make(width, height,
      format == core::PaintPixelFormat::rgba16f ? kRGBA_F16_SkColorType : kRGBA_8888_SkColorType,
      kPremul_SkAlphaType);
}

// Level of detail for the GPU copy: the coarsest level whose pixels still map to
// at most one screen pixel. Zoomed out, uploads shrink by 4x per level, and the
// level replaces mipmaps: writing mipmapped surfaces made the GPU regenerate
// whole mip chains for every repainted tile.
int level_of_detail(double texel) noexcept {
  int lod = 0;
  while (lod < 5 && texel > 0 && texel * double(1 << (lod + 1)) <= 1.0) ++lod;
  return lod;
}

// Half-float decoding for averaging, without bit manipulation per channel.
const std::vector<float>& half_table() {
  static const auto table = [] {
    std::vector<float> result(65536);
    for (std::uint32_t i = 0; i < 65536; ++i) result[i] = core::paint_half_to_float(static_cast<std::uint16_t>(i));
    return result;
  }();
  return table;
}

// Premultiplication of 8-bit straight values without a division per channel.
const std::array<std::array<std::uint8_t, 256>, 256>& premultiply_table() noexcept {
  static const auto table = [] {
    std::array<std::array<std::uint8_t, 256>, 256> result{};
    for (unsigned a = 0; a < 256; ++a)
      for (unsigned c = 0; c < 256; ++c) result[a][c] = static_cast<std::uint8_t>((c * a + 127) / 255);
    return result;
  }();
  return table;
}

// One surface pixel: the premultiplied average of a 2^lod block of `tile` pixels.
void block(const core::PaintTile* tile, int bx, int by, int lod, std::uint8_t* out) {
  const int side = 1 << lod;
  const auto* bytes = tile->bytes().data();
  const int x0 = bx * side, y0 = by * side;
  if (tile->format() == core::PaintPixelFormat::rgba8) {
    unsigned sum[4]{};
    const auto& premultiply = premultiply_table();
    for (int y = y0; y < y0 + side; ++y) {
      const auto* p = bytes + (std::size_t(y) * core::kPaintTileSize + std::size_t(x0)) * 4;
      for (int x = 0; x < side; ++x, p += 4) {
        const auto& row = premultiply[p[3]];
        sum[0] += row[p[0]]; sum[1] += row[p[1]]; sum[2] += row[p[2]]; sum[3] += p[3];
      }
    }
    const unsigned count = unsigned(side * side), half = count / 2;
    for (int c = 0; c < 4; ++c) out[c] = static_cast<std::uint8_t>((sum[c] + half) / count);
    return;
  }
  if (lod == 0) { std::memcpy(out, bytes + (std::size_t(y0) * core::kPaintTileSize + std::size_t(x0)) * 8, 8); return; }
  float sum[4]{};
  const auto& decode = half_table();
  for (int y = y0; y < y0 + side; ++y) {
    const auto* p = bytes + (std::size_t(y) * core::kPaintTileSize + std::size_t(x0)) * 8;
    for (int x = 0; x < side; ++x, p += 8)
      for (int c = 0; c < 4; ++c) sum[c] += decode[std::size_t(p[c * 2]) | (std::size_t(p[c * 2 + 1]) << 8)];
  }
  for (int c = 0; c < 4; ++c) {
    const auto half = core::paint_float_to_half(sum[c] / float(side * side));
    std::memcpy(out + c * 2, &half, 2);
  }
}

// Full-resolution conversion of `count` pixels of one tile row (lod 0): 8-bit
// straight sRGB is premultiplied through the table; half floats copy as stored.
void convert_row(const core::PaintTile* tile, int x0, int y, int count, std::uint8_t* out) {
  const auto* bytes = tile->bytes().data();
  if (tile->format() == core::PaintPixelFormat::rgba16f) {
    std::memcpy(out, bytes + (std::size_t(y) * core::kPaintTileSize + std::size_t(x0)) * 8, std::size_t(count) * 8);
    return;
  }
  const auto& premultiply = premultiply_table();
  const auto* p = bytes + (std::size_t(y) * core::kPaintTileSize + std::size_t(x0)) * 4;
  for (int x = 0; x < count; ++x, p += 4, out += 4) {
    const auto& row = premultiply[p[3]];
    out[0] = row[p[0]]; out[1] = row[p[1]]; out[2] = row[p[2]]; out[3] = p[3];
  }
}

// The halo ring at `lod`, in surface format and image order: top row, bottom
// row (side + 2 pixels each), then the left and right columns (side each).
std::vector<std::uint8_t> lod_ring(const std::array<std::shared_ptr<const core::PaintTile>, 8>& neighbours,
                                   int lod, std::size_t pixel) {
  const int side = core::kPaintTileSize >> lod, last = side - 1;
  std::vector<std::uint8_t> ring(std::size_t(4 * side + 4) * pixel, 0);
  auto* out = ring.data();
  const auto put = [&](const core::PaintTile* tile, int bx, int by) {
    if (tile) block(tile, bx, by, lod, out);
    out += pixel;
  };
  put(neighbours[0].get(), last, last);
  for (int x = 0; x < side; ++x) put(neighbours[1].get(), x, last);
  put(neighbours[2].get(), 0, last);
  put(neighbours[5].get(), last, 0);
  for (int x = 0; x < side; ++x) put(neighbours[6].get(), x, 0);
  put(neighbours[7].get(), 0, 0);
  for (int y = 0; y < side; ++y) put(neighbours[3].get(), last, y);
  for (int y = 0; y < side; ++y) put(neighbours[4].get(), 0, y);
  return ring;
}

// GPU updates for one tile, prepared off the render thread.
struct TileUpdate {
  ResidentTile* entry;
  const core::PaintTile* tile;
  std::array<std::shared_ptr<const core::PaintTile>, 8> neighbours;
  bool full{}, ring{};
  std::array<int, 4> rect{};  // changed tile pixels, inclusive
  std::vector<std::uint8_t> pixels;  // full haloed image, or the changed block rectangle
  std::vector<std::uint8_t> new_ring;
};

void prepare_update(TileUpdate& update, int lod, std::size_t pixel) {
  const int side = core::kPaintTileSize >> lod, haloed = side + 2;
  if (update.ring || update.full) update.new_ring = lod_ring(update.neighbours, lod, pixel);
  if (update.full) {
    update.pixels.assign(std::size_t(haloed) * std::size_t(haloed) * pixel, 0);
    const auto row = [&](int y) { return update.pixels.data() + std::size_t(y) * std::size_t(haloed) * pixel; };
    for (int y = 0; y < side; ++y) {
      if (lod == 0) { convert_row(update.tile, 0, y, side, row(y + 1) + pixel); continue; }
      for (int x = 0; x < side; ++x) block(update.tile, x, y, lod, row(y + 1) + std::size_t(x + 1) * pixel);
    }
    const auto* ring = update.new_ring.data();
    std::memcpy(row(0), ring, std::size_t(haloed) * pixel);
    std::memcpy(row(side + 1), ring + std::size_t(haloed) * pixel, std::size_t(haloed) * pixel);
    for (int y = 0; y < side; ++y) {
      std::memcpy(row(y + 1), ring + std::size_t(2 * haloed + y) * pixel, pixel);
      std::memcpy(row(y + 1) + std::size_t(side + 1) * pixel, ring + std::size_t(2 * haloed + side + y) * pixel, pixel);
    }
    return;
  }
  const auto& r = update.rect;
  if (r[0] > r[2] || r[1] > r[3]) return;
  const int bx0 = r[0] >> lod, by0 = r[1] >> lod, bx1 = r[2] >> lod, by1 = r[3] >> lod;
  update.rect = {bx0, by0, bx1, by1};
  const int width = bx1 - bx0 + 1;
  update.pixels.resize(std::size_t(width) * std::size_t(by1 - by0 + 1) * pixel);
  for (int y = by0; y <= by1; ++y) {
    auto* out = update.pixels.data() + std::size_t(y - by0) * std::size_t(width) * pixel;
    if (lod == 0) { convert_row(update.tile, bx0, y, width, out); continue; }
    for (int x = bx0; x <= bx1; ++x) block(update.tile, x, y, lod, out + std::size_t(x - bx0) * pixel);
  }
}

// Evicts least recently drawn tiles, never ones drawn this frame.
void evict_to_budget(TileCache& cache, std::uint64_t frame_start) {
  constexpr std::size_t budget = 512ULL * 1024 * 1024;
  while (cache.bytes > budget) {
    const auto victim = std::ranges::min_element(cache.entries, {}, [](const auto& entry) { return entry.second.sequence; });
    if (victim == cache.entries.end() || victim->second.sequence > frame_start) break;
    cache.bytes -= victim->second.bytes;
    release_slot(victim->second);
    cache.entries.erase(victim);
  }
  // Keep one empty page per kind as the reserve; release the rest.
  std::map<std::tuple<const void*, core::PaintPixelFormat, int>, bool> kept;
  std::erase_if(cache.pages, [&](const auto& page) {
    if (int(page->free_slots.size()) != page->columns * page->columns) return false;
    auto& seen = kept[{page->context, page->format, page->lod}];
    if (!seen) { seen = true; return false; }
    return true;
  });
}

// One edge-AA image-set draw of resident or reduced tile images.
void draw_tile_set(SkCanvas& canvas, std::vector<SkCanvas::ImageSetEntry>& entries, core::PaintPixelFormat format,
                   bool stale, bool nearest, SceneDrawMetrics& metrics) {
  SkPaint paint;
  paint.setAlphaf(stale ? .55F : 1.F);
  if (format == core::PaintPixelFormat::rgba8) paint.setColorFilter(SkColorFilters::SRGBToLinearGamma());
  // The uploaded level is never minified by more than 2x, so bilinear suffices.
  // Magnified pixel art keeps hard pixel squares.
  // Anti-aliasing Off output (OUTPUT-005) keeps painted pixels hard as well.
  const SkSamplingOptions sampling(nearest || !artwork_antialias() ? SkFilterMode::kNearest : SkFilterMode::kLinear);
  // One image-set draw antialiases only the layer's outer tile edges. Separate
  // antialiased rects would each half-cover shared edges, which composites to a
  // visible grid of lighter lines under dynamic MSAA at fractional zoom.
  canvas.experimental_DrawEdgeAAImageSet(entries.data(), static_cast<int>(entries.size()), nullptr, nullptr,
                                         sampling, &paint, SkCanvas::kFast_SrcRectConstraint);
  ++metrics.draw_calls;
}

unsigned outer_edges(const core::PaintTileMap& tiles, core::PaintTileKey key) {
  unsigned edges = SkCanvas::kNone_QuadAAFlags;
  if (!tiles.contains({key.x - 1, key.y})) edges |= SkCanvas::kLeft_QuadAAFlag;
  if (!tiles.contains({key.x, key.y - 1})) edges |= SkCanvas::kTop_QuadAAFlag;
  if (!tiles.contains({key.x + 1, key.y})) edges |= SkCanvas::kRight_QuadAAFlag;
  if (!tiles.contains({key.x, key.y + 1})) edges |= SkCanvas::kBottom_QuadAAFlag;
  return edges;
}

thread_local bool reduced_cpu_tiles = false;

// Copies the drawn tiles 1:1 into one reusable image covering the visible part of
// the layer, then draws it with the layer's cubic or Lanczos resampling.
bool draw_resampled(SkCanvas& canvas, const std::vector<SkCanvas::ImageSetEntry>& entries, const core::PaintRaster& raster,
                    double size, bool stale, SceneDrawMetrics& metrics) {
  const double density = core::kPaintTileSize / size;  // layer pixels per local unit
  SkRect bounds = SkRect::MakeEmpty();
  for (const auto& entry : entries) bounds.join(entry.fDstRect);
  SkRect visible = canvas.getLocalClipBounds();
  // Kernel support: three pixels around the visible part.
  visible.outset(float(4 / density), float(4 / density));
  if (!bounds.intersect(visible)) return true;
  const int x0 = int(std::floor(bounds.left() * density)), y0 = int(std::floor(bounds.top() * density));
  const int x1 = int(std::ceil(bounds.right() * density)), y1 = int(std::ceil(bounds.bottom() * density));
  const int width = x1 - x0, height = y1 - y0;
  if (width <= 0 || height <= 0 || std::int64_t(width) * height > (std::int64_t(1) << 26)) return false;
  // One intermediate per context and format, reused while large enough.
  struct Intermediate { const void* context{}; core::PaintPixelFormat format{}; sk_sp<SkSurface> surface; };
  auto& cached = render_caches().get<Intermediate>();
  const auto context = canvas.recordingContext();
  if (!cached.surface || cached.context != context || cached.format != raster.format ||
      cached.surface->width() < width || cached.surface->height() < height) {
    const int w = std::max(width, cached.surface && cached.context == context ? cached.surface->width() : 0);
    const int h = std::max(height, cached.surface && cached.context == context ? cached.surface->height() : 0);
    const auto info = surface_info(raster.format, (w + 255) / 256 * 256, (h + 255) / 256 * 256);
    cached.surface = context ? SkSurfaces::RenderTarget(context, skgpu::Budgeted::kYes, info) : SkSurfaces::Raster(info);
    cached.context = context;
    cached.format = raster.format;
    if (!cached.surface) { ++metrics.image_surface_failures; return false; }
  }
  auto* target = cached.surface->getCanvas();
  target->save();
  target->clipRect(SkRect::MakeWH(float(width), float(height)));
  target->clear(SK_ColorTRANSPARENT);
  SkPaint copy;
  copy.setBlendMode(SkBlendMode::kSrc);
  for (const auto& entry : entries) {
    const auto destination = SkRect::MakeXYWH(float(entry.fDstRect.left() * density - x0), float(entry.fDstRect.top() * density - y0),
                                              float(core::kPaintTileSize), float(core::kPaintTileSize));
    target->drawImageRect(entry.fImage.get(), entry.fSrcRect, destination, SkSamplingOptions(SkFilterMode::kNearest),
                          &copy, SkCanvas::kStrict_SrcRectConstraint);
  }
  target->restore();
  const auto image = cached.surface->makeImageSnapshot(SkIRect::MakeWH(width, height));
  if (!image) return false;
  SkPaint paint;
  paint.setAlphaf(stale ? .55F : 1.F);
  if (raster.format == core::PaintPixelFormat::rgba8) paint.setColorFilter(SkColorFilters::SRGBToLinearGamma());
  const auto destination = SkRect::MakeXYWH(float(x0 / density), float(y0 / density), float(width / density), float(height / density));
  if (raster.resampling == core::PaintResampling::lanczos) {
    const auto effect = lanczos_effect();
    if (!effect) return false;
    const auto local = SkMatrix::Translate(float(x0 / density), float(y0 / density)) *
                       SkMatrix::Scale(float(1 / density), float(1 / density));
    SkRuntimeShaderBuilder builder(effect);
    builder.child("image") = image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest));
    paint.setShader(builder.makeShader(&local));
    canvas.drawRect(destination, paint);
  } else {
    const SkSamplingOptions sampling = !artwork_antialias() ? SkSamplingOptions(SkFilterMode::kNearest)
        : raster.resampling == core::PaintResampling::catmull_rom ? SkSamplingOptions(SkCubicResampler::CatmullRom())
                                                                  : SkSamplingOptions(SkCubicResampler::Mitchell());
    canvas.drawImageRect(image.get(), SkRect::MakeWH(float(width), float(height)), destination, sampling, &paint,
                         SkCanvas::kFast_SrcRectConstraint);
  }
  ++metrics.draw_calls;
  return true;
}

// Thumbnails: CPU canvases far below tile resolution draw block-averaged
// levels built per draw, without touching the resident tile cache.
bool draw_reduced_paint_raster(SkCanvas& canvas, const core::PaintRaster& raster, bool stale, double texel,
                               const core::RasterWarpMesh* warp, SceneDrawMetrics& metrics) {
  const double size = core::kPaintTileSize / raster.density;
  const SkRect visible = canvas.getLocalClipBounds();
  const std::size_t pixel = pixel_bytes(raster.format);
  const int lod = level_of_detail(texel), side = core::kPaintTileSize >> lod, haloed = side + 2;
  std::vector<TileUpdate> updates;
  std::vector<SkCanvas::ImageSetEntry> entries;
  const auto patch_of = warp_tiles(warp);
  std::vector<core::PaintTileKey> patches;
  for (const auto& [key, tile] : raster.tiles) {
    const auto destination = SkRect::MakeXYWH(static_cast<float>(key.x * size), static_cast<float>(key.y * size),
                                              static_cast<float>(size), static_cast<float>(size));
    const auto* patch = warp_tile(patch_of, key);
    if ((warp && !patch) || !SkRect::Intersects(patch ? *patch : destination, visible)) continue;
    patches.push_back(key);
    TileUpdate update{nullptr, tile.get(), neighbours_of(raster.tiles, key)};
    update.full = true;
    updates.push_back(std::move(update));
    entries.emplace_back(nullptr, SkRect::MakeXYWH(1, 1, float(side), float(side)), destination, 1.F,
                         outer_edges(raster.tiles, key));
  }
  core::parallel_work(updates.size(), updates.size() * std::size_t(side) * std::size_t(side),
      [&](std::size_t index) { prepare_update(updates[index], lod, pixel); });
  for (std::size_t i = 0; i < updates.size(); ++i)
    entries[i].fImage = SkImages::RasterFromData(surface_info(raster.format, haloed, haloed),
        SkData::MakeWithCopy(updates[i].pixels.data(), updates[i].pixels.size()), std::size_t(haloed) * pixel);
  compact_entries(entries, patches);
  if (warp) draw_warped_tiles(canvas, entries, patches, *warp, raster.format, stale, false, metrics);
  else if (!entries.empty()) draw_tile_set(canvas, entries, raster.format, stale, false, metrics);
  return true;
}

}  // namespace

void clear_paint_tile_cache() noexcept { tile_cache() = {}; }

ReducedPaintTileScope::ReducedPaintTileScope() noexcept : previous_(reduced_cpu_tiles) { reduced_cpu_tiles = true; }
ReducedPaintTileScope::~ReducedPaintTileScope() { reduced_cpu_tiles = previous_; }

namespace {
// Draws one tile set; `layer` keys its resident tiles and level of detail.
bool draw_paint_tiles(SkCanvas& canvas, const std::string& layer, const core::PaintRaster& raster, bool stale,
                      const core::RasterWarpMesh* warp, SceneDrawMetrics& metrics) {
  auto& cache = tile_cache();
  const auto context = canvas.recordingContext();
  const double size = core::kPaintTileSize / raster.density;
  const SkRect visible = canvas.getLocalClipBounds();
  const std::size_t pixel = pixel_bytes(raster.format);
  const double texel = canvas.getTotalMatrix().getMinScale() * size / core::kPaintTileSize;
  if (!context && reduced_cpu_tiles && level_of_detail(texel) > 0)
    return draw_reduced_paint_raster(canvas, raster, stale, texel, warp, metrics);
  // The layer's level changes with hysteresis, so zooming around a level
  // boundary does not convert every tile back and forth.
  int lod = 0;
  if (context) {
    auto& current = cache.layer_lod.try_emplace(layer, -1).first->second;
    const int wanted = level_of_detail(texel);
    if (current < 0) current = wanted;
    const double ratio = texel * double(1 << current);  // screen pixels per surface pixel
    if (ratio > 1.15 || ratio < .45) current = wanted;
    lod = current;
  }
  std::vector<SkCanvas::ImageSetEntry> entries;
  std::vector<ResidentTile*> drawn;
  const auto patch_of = warp_tiles(warp);
  std::vector<core::PaintTileKey> patches;
  std::vector<TileUpdate> updates;
  const auto frame_start = cache.sequence;
  // Tiles still held at another level convert within a per-frame budget, nearest
  // the view center first; until then they draw from their old level.
  struct Conversion { ResidentTile* entry; std::shared_ptr<const core::PaintTile> tile;
                      std::array<std::shared_ptr<const core::PaintTile>, 8> neighbours; float distance; std::size_t index; };
  std::vector<Conversion> conversions;
  const float center_x = visible.centerX(), center_y = visible.centerY();
  for (const auto& [key, tile] : raster.tiles) {
    const auto destination = SkRect::MakeXYWH(static_cast<float>(key.x * size), static_cast<float>(key.y * size),
                                              static_cast<float>(size), static_cast<float>(size));
    const auto* patch = warp_tile(patch_of, key);
    if ((warp && !patch) || !SkRect::Intersects(patch ? *patch : destination, visible)) continue;
    auto& entry = cache.entries[{layer, key}];
    const auto neighbours = neighbours_of(raster.tiles, key);
    const bool fresh = context ? (!entry.page || entry.context != context || entry.format != raster.format)
                               : (!entry.image || entry.context != context || entry.format != raster.format);
    const bool same_neighbours = !fresh && std::ranges::equal(entry.neighbours, neighbours,
        [](const auto& weak, const auto& strong) {
          // An expired old neighbour still differs from a missing neighbour:
          // the resident halo must be cleared when the tile was erased.
          return !weak.owner_before(strong) && !strong.owner_before(weak);
        });
    const bool same_source = !fresh && entry.source.lock() == tile;
    if (!context) {
      // CPU canvases (export, thumbnails): full-resolution raster images.
      if (fresh || !same_source || !same_neighbours) {
        entry.ring = halo_ring(neighbours, pixel);
        entry.image = haloed_image(*tile, entry.ring);
        release_slot(entry);
        entry.context = context;
        entry.lod = lod;
        entry.format = raster.format;
        entry.source = tile;
        for (std::size_t i = 0; i < 8; ++i) entry.neighbours[i] = neighbours[i];
        cache.bytes -= entry.bytes;
        entry.bytes = entry.image ? entry.image->imageInfo().computeMinByteSize() : 0;
        cache.bytes += entry.bytes;
        ++metrics.image_uploads;
      }
    } else {
      const bool changed = fresh || !same_source || !same_neighbours;
      if (!fresh && !changed && entry.lod != lod) {
        // Unchanged content at another level: convert later if over budget.
        const float dx = destination.centerX() - center_x, dy = destination.centerY() - center_y;
        conversions.push_back({&entry, tile, neighbours, dx * dx + dy * dy, entries.size()});
      } else if (changed || entry.lod != lod) {
        // New or changed content uploads at the layer's level now.
        const bool relevel = fresh || entry.lod != lod;
        if (relevel) {
          release_slot(entry);
          cache.bytes -= entry.bytes;
          entry.bytes = 0;
          if (!acquire_slot(cache, entry, context, raster.format, lod)) {
            // The GPU refused a new atlas page: draw this tile from a raster
            // image, so a failed allocation never leaves a hole in the layer.
            // The slot is retried next frame.
            ++metrics.image_surface_failures;
            const bool same_image = entry.image && entry.format == raster.format && entry.source.lock() == tile &&
                std::ranges::equal(entry.neighbours, neighbours, [](const auto& weak, const auto& strong) {
                  return !weak.owner_before(strong) && !strong.owner_before(weak);
                });
            if (!same_image) {
              entry.ring = halo_ring(neighbours, pixel);
              entry.image = haloed_image(*tile, entry.ring);
              entry.format = raster.format;
              entry.source = tile;
              for (std::size_t i = 0; i < 8; ++i) entry.neighbours[i] = neighbours[i];
              ++metrics.image_uploads;
            }
            entry.context = context;
            entry.lod = 0;
            entry.revision = 0;
            entry.bytes = entry.image ? entry.image->imageInfo().computeMinByteSize() : 0;
            cache.bytes += entry.bytes;
            if (!entry.image) continue;
            entry.sequence = ++cache.sequence;
            entries.emplace_back(nullptr, SkRect::MakeEmpty(), destination, 1.F, outer_edges(raster.tiles, key));
            drawn.push_back(&entry);
            patches.push_back(key);
            continue;
          }
          entry.image.reset();
          entry.context = context;
          entry.lod = lod;
          entry.format = raster.format;
          entry.revision = 0;
          entry.bytes = std::size_t(entry.page->slot_side) * std::size_t(entry.page->slot_side) * pixel;
          cache.bytes += entry.bytes;
        }
        TileUpdate update{&entry, tile.get(), neighbours};
        update.full = relevel;
        update.ring = !same_neighbours;
        if (!same_source && !relevel) {
          // A revision of the tile the slot holds rewrites only what changed.
          const auto& revision = tile->revision();
          update.full = entry.revision == 0 || revision.predecessor != entry.revision;
          update.rect = revision.changed;
        }
        entry.source = tile;
        entry.revision = tile->revision().id;
        for (std::size_t i = 0; i < 8; ++i) entry.neighbours[i] = neighbours[i];
        updates.push_back(std::move(update));
      }
    }
    entry.sequence = ++cache.sequence;
    const auto edges = outer_edges(raster.tiles, key);
    entries.emplace_back(nullptr, SkRect::MakeEmpty(), destination, 1.F, edges);
    drawn.push_back(&entry);
    patches.push_back(key);
  }
  if (context && !conversions.empty()) {
    // Each conversion reads a whole full-resolution tile whatever the target
    // level, so the per-frame budget counts tiles (a few milliseconds' worth).
    constexpr std::size_t kConversionsPerFrame = 16;
    std::ranges::sort(conversions, {}, &Conversion::distance);
    std::size_t converted = 0;
    const std::size_t slot_bytes = std::size_t((core::kPaintTileSize >> lod) + 2) * std::size_t((core::kPaintTileSize >> lod) + 2) * pixel;
    for (auto& conversion : conversions) {
      if (converted == kConversionsPerFrame) break;
      // Conversions only use free slots; the reserve page arrives next frame.
      if (free_slots(cache, context, raster.format, lod) == 0) break;
      auto& entry = *conversion.entry;
      AtlasPage* old_page = entry.page;
      const int old_slot = entry.slot;
      if (!acquire_slot(cache, entry, context, raster.format, lod)) break;
      if (old_page) old_page->free_slots.push_back(old_slot);
      cache.bytes -= entry.bytes;
      entry.lod = lod;
      entry.bytes = slot_bytes;
      cache.bytes += entry.bytes;
      entry.revision = conversion.tile->revision().id;
      TileUpdate update{&entry, conversion.tile.get(), conversion.neighbours};
      update.full = true;
      update.ring = true;
      updates.push_back(std::move(update));
      ++converted;
    }
    if (converted < conversions.size()) metrics.paint_refine_pending = true;
  }
  // Block averaging and conversion run in parallel; texture writes stay here.
  core::parallel_work(updates.size(), updates.size() * std::size_t(core::kPaintTileSize) * std::size_t(core::kPaintTileSize),
      [&](std::size_t index) { prepare_update(updates[index], updates[index].entry->lod, pixel); });
  bool gpu_pixels = false;
  for (auto& update : updates) {
    auto& entry = *update.entry;
    auto& page = *entry.page;
    page.image.reset();  // a held snapshot would force a copy-on-write of the page
    auto& surface = *page.surface;
    const int side = page.slot_side - 2, haloed = page.slot_side;
    const auto origin = slot_origin(page, entry.slot);
    const auto write = [&](const void* data, int width, int height, std::size_t stride, int x, int y) {
      surface.writePixels(SkPixmap(surface_info(raster.format, width, height), data, stride), origin.x() + x, origin.y() + y);
    };
    if (update.full) {
      write(update.pixels.data(), haloed, haloed, std::size_t(haloed) * pixel, 0, 0);
      entry.ring = std::move(update.new_ring);
    } else {
      const auto& r = update.rect;
      if (!update.pixels.empty())
        write(update.pixels.data(), r[2] - r[0] + 1, r[3] - r[1] + 1, std::size_t(r[2] - r[0] + 1) * pixel, r[0] + 1, r[1] + 1);
      if (update.ring && update.new_ring != entry.ring) {
        // A repainted neighbour only matters when its edge pixels changed.
        const auto* ring = update.new_ring.data();
        write(ring, haloed, 1, std::size_t(haloed) * pixel, 0, 0);
        write(ring + std::size_t(haloed) * pixel, haloed, 1, std::size_t(haloed) * pixel, 0, side + 1);
        write(ring + std::size_t(2 * haloed) * pixel, 1, side, pixel, 0, 1);
        write(ring + std::size_t(2 * haloed + side) * pixel, 1, side, pixel, side + 1, 1);
        entry.ring = std::move(update.new_ring);
      }
    }
    // A GPU mixing stroke's tiles and halos draw from the GPU: their bytes are stale.
    if (auto* direct = GrAsDirectContext(context))
      gpu_pixels = paint_mix::draw_gpu_pixels(*direct, surface, origin, entry.lod, raster.format, *update.tile, update.neighbours,
                                             update.full ? std::nullopt : std::optional(update.rect)) || gpu_pixels;
    metrics.image_upload_bytes += update.pixels.size();
    ++metrics.image_uploads;
  }
  if (gpu_pixels) paint_mix::submit_gpu_pixels(*GrAsDirectContext(context));
  for (std::size_t i = 0; i < entries.size(); ++i) {
    auto& entry = *drawn[i];
    if (context && entry.page) {
      auto& page = *entry.page;
      if (!page.image) page.image = page.surface->makeImageSnapshot();
      const auto origin = slot_origin(page, entry.slot);
      const float side = float(page.slot_side - 2);
      entries[i].fImage = page.image;
      entries[i].fSrcRect = SkRect::MakeXYWH(float(origin.x() + 1), float(origin.y() + 1), side, side);
    } else {
      entries[i].fImage = entry.image;
      entries[i].fSrcRect = SkRect::MakeXYWH(1, 1, float(core::kPaintTileSize), float(core::kPaintTileSize));
    }
  }
  compact_entries(entries, patches);
  evict_to_budget(cache, frame_start);
  // Allocate the next page now, before a large dab needs its slots.
  if (context && free_slots(cache, context, raster.format, lod) < kReserveSlots)
    (void)allocate_page(cache, context, raster.format, lod);
  if (entries.empty()) return true;
  // Cubic and Lanczos filters reach past a tile's one-pixel halo, so near or
  // above 1:1 the visible tiles are first copied 1:1 into one image, which is
  // then resampled once: no seams at tile edges. Zoomed out, the level of detail
  // already averaged the pixels, and bilinear suffices.
  const auto mode = raster.resampling;
  if (warp) {
    draw_warped_tiles(canvas, entries, patches, *warp, raster.format, stale, mode == core::PaintResampling::nearest && texel >= 1,
                      metrics);
    return true;
  }
  const bool filtered = mode == core::PaintResampling::bicubic || mode == core::PaintResampling::catmull_rom ||
                        mode == core::PaintResampling::lanczos;
  if (filtered && lod == 0 && draw_resampled(canvas, entries, raster, size, stale, metrics)) return true;
  draw_tile_set(canvas, entries, raster.format, stale, mode == core::PaintResampling::nearest && texel >= 1, metrics);
  return true;
}

}  // namespace

bool draw_paint_raster(SkCanvas& canvas, const core::DrawItem& item, SceneDrawMetrics& metrics) {
  if (!item.paint_raster) return false;
  const auto& raster = *item.paint_raster;
  const std::string layer = item.source.text().empty() ? item.owner.text() : item.source.text();
  draw_paint_tiles(canvas, layer, raster, item.stale, item.raster_warp.get(), metrics);
  if (const auto& floating = raster.floating; floating && !floating->tiles.empty()) {
    // Lifted pixels keep their own resident tiles, so moving them only changes
    // this matrix (layer pixels to local units: m.tx / density).
    const auto& m = floating->matrix;
    const auto unit = static_cast<float>(1 / raster.density);
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.concat(SkMatrix::MakeAll(float(m.a), float(m.c), float(m.tx) * unit, float(m.b), float(m.d), float(m.ty) * unit, 0, 0, 1));
    draw_paint_tiles(canvas, layer + "#floating", {raster.density, raster.format, floating->tiles, raster.resampling, {}}, item.stale,
                     nullptr, metrics);
  }
  return true;
}

}  // namespace vecto::renderer::detail
