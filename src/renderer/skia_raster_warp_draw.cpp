#include "skia_raster_warp_draw.hpp"

#include "include/core/SkColorFilter.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/core/SkVertices.h"

#include <algorithm>

namespace vecto::renderer::detail {
namespace {
std::uint64_t tile_key(std::int32_t x, std::int32_t y) noexcept {
  return (std::uint64_t(std::uint32_t(x)) << 32U) | std::uint32_t(y);
}
}  // namespace

SkRect sk_rect(core::Rect rect) noexcept {
  return SkRect::MakeXYWH(float(rect.x), float(rect.y), float(rect.width), float(rect.height));
}

void draw_raster_warp_patch(SkCanvas& canvas, const core::RasterWarpPatch& patch, const SkPaint& paint,
                            SceneDrawMetrics& metrics) {
  if (patch.indices.empty() || patch.positions.size() != patch.rest_positions.size()) return;
  SkVertices::Builder builder(SkVertices::kTriangles_VertexMode, int(patch.positions.size()),
                              int(patch.indices.size()), SkVertices::kHasTexCoords_BuilderFlag);
  for (std::size_t i = 0; i < patch.positions.size(); ++i) {
    builder.positions()[i] = SkPoint::Make(float(patch.positions[i].x), float(patch.positions[i].y));
    builder.texCoords()[i] = SkPoint::Make(float(patch.rest_positions[i].x), float(patch.rest_positions[i].y));
  }
  std::copy(patch.indices.begin(), patch.indices.end(), builder.indices());
  // Triangles abut exactly, so the default (non-antialiased) fill leaves no seams.
  canvas.drawVertices(builder.detach(), SkBlendMode::kSrcOver, paint);
  ++metrics.draw_calls;
}

void draw_warped_tiles(SkCanvas& canvas, const std::vector<SkCanvas::ImageSetEntry>& entries,
                       const std::vector<core::PaintTileKey>& keys, const core::RasterWarpMesh& warp,
                       core::PaintPixelFormat format, bool stale, bool nearest, SceneDrawMetrics& metrics) {
  SkPaint paint;
  paint.setAlphaf(stale ? .55F : 1.F);
  if (format == core::PaintPixelFormat::rgba8) paint.setColorFilter(SkColorFilters::SRGBToLinearGamma());
  const SkSamplingOptions sampling(nearest ? SkFilterMode::kNearest : SkFilterMode::kLinear);
  std::unordered_map<std::uint64_t, std::size_t> entry_of;
  for (std::size_t i = 0; i < entries.size(); ++i) entry_of.emplace(tile_key(keys[i].x, keys[i].y), i);
  std::vector<sk_sp<SkShader>> shaders(entries.size());
  for (const auto& patch : warp.patches) {
    const auto found = entry_of.find(tile_key(patch.tile_x, patch.tile_y));
    if (found == entry_of.end()) continue;
    auto& shader = shaders[found->second];
    if (!shader) {
      const auto& entry = entries[found->second];
      const auto local = SkMatrix::RectToRect(entry.fSrcRect, entry.fDstRect);
      shader = entry.fImage->makeShader(SkTileMode::kClamp, SkTileMode::kClamp, sampling, &local);
    }
    paint.setShader(shader);
    draw_raster_warp_patch(canvas, patch, paint, metrics);
  }
}

WarpTileIndex warp_tiles(const core::RasterWarpMesh* warp) {
  WarpTileIndex result;
  if (warp)
    for (const auto& patch : warp->patches) {
      const auto [at, added] = result.emplace(tile_key(patch.tile_x, patch.tile_y), sk_rect(patch.target_bounds));
      if (!added) at->second.join(sk_rect(patch.target_bounds));
    }
  return result;
}

const SkRect* warp_tile(const WarpTileIndex& tiles, core::PaintTileKey key) noexcept {
  const auto found = tiles.find(tile_key(key.x, key.y));
  return found == tiles.end() ? nullptr : &found->second;
}

void compact_entries(std::vector<SkCanvas::ImageSetEntry>& entries, std::vector<core::PaintTileKey>& keys) {
  std::size_t kept = 0;
  for (std::size_t i = 0; i < entries.size(); ++i)
    if (entries[i].fImage) { entries[kept] = std::move(entries[i]); keys[kept++] = keys[i]; }
  entries.resize(kept);
  keys.resize(kept);
}
}  // namespace vecto::renderer::detail
