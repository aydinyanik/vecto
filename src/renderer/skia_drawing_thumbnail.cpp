#include "skia_drawing_thumbnail.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>

namespace vecto::renderer {

std::vector<std::array<float, 4>> render_artboard_thumbnail(
    const core::EvaluatedArtboard& board, core::Rect frame, std::vector<core::DrawItem> items, int width, int height) {
  std::vector<std::array<float, 4>> pixels;
  const auto& bounds = frame;
  if (width <= 0 || height <= 0 || width > 1024 || height > 1024 || bounds.width <= 0 || bounds.height <= 0)
    return pixels;
  auto surface = SkSurfaces::Raster(working_info(width, height));
  if (!surface) return pixels;
  core::EvaluatedScene scene;
  scene.quality = core::EvaluationQuality::final;
  scene.artboards = {board};
  scene.artboard_bounds = board.world_bounds;
  scene.items = std::move(items);
  const double scale = std::min(width / bounds.width, height / bounds.height);
  const core::CanvasProjection projection{scale, {-bounds.x * scale, -bounds.y * scale}, 1};
  // One-shot raster draw: its caches end with it.
  RenderCaches caches;
  {
    const RenderCacheScope bound(caches);
    const detail::ReducedPaintTileScope reduced;
    (void)draw_evaluated_scene(*surface->getCanvas(), scene, std::uint32_t(width), std::uint32_t(height), {},
                               width, height, 1, nullptr, nullptr, nullptr, false, &projection);
  }
  pixels.resize(std::size_t(width) * std::size_t(height));
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  if (!surface->readPixels(SkPixmap(info, pixels.data(), std::size_t(width) * sizeof(pixels.front())), 0, 0))
    pixels.clear();
  return pixels;
}

}  // namespace vecto::renderer
