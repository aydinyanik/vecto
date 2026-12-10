#include "skia_paint_backdrop.hpp"
#include "skia_adapter_conversions.hpp"
#include "skia_scene_draw.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <vector>

namespace vecto::renderer {
namespace {

struct BackdropScene {
  std::shared_ptr<const core::EvaluatedScene> source;
  std::size_t count{};
  std::function<bool(const core::DrawItem&)> keep;
  std::once_flag once;
  core::EvaluatedScene below;
};

}  // namespace

core::PaintBackdrop::Renderer paint_backdrop_renderer(
    std::shared_ptr<const core::EvaluatedScene> scene, std::size_t count, core::AffineTransform world_to_pixel) {
  return paint_sample_renderer(std::move(scene), count, world_to_pixel, {});
}

core::PaintBackdrop::Renderer paint_sample_renderer(
    std::shared_ptr<const core::EvaluatedScene> scene, std::size_t count, core::AffineTransform world_to_pixel,
    std::function<bool(const core::DrawItem&)> keep) {
  auto state = std::make_shared<BackdropScene>();
  state->source = std::move(scene);
  state->count = count;
  state->keep = std::move(keep);
  return [state, world_to_pixel](core::PaintTileKey key) -> std::shared_ptr<const core::PaintBackdrop::Pixels> {
    std::call_once(state->once, [&] {
      // The items below the layer; overlays and damage tracking are not artwork.
      auto& below = state->below;
      below = *state->source;
      const auto& all = state->source->items.view();
      below.items = std::vector<core::DrawItem>(all.begin(), all.begin() + std::ptrdiff_t(std::min(state->count, all.size())));
      if (state->keep)
        for (auto& item : below.items)
          if (!state->keep(item)) item.paint_visible = false;
      below.onion_ghosts.clear();
      below.manipulation_proxies.clear();
      below.dirty_region.reset();
      below.dirty_item_indices.clear();
      below.full_redraw = true;
      state->source.reset();
    });
    if (state->below.items.empty()) return nullptr;
    constexpr int side = core::kPaintTileSize;
    const auto& m = world_to_pixel;
    const double scale = std::sqrt(std::abs(m.a * m.d - m.b * m.c));
    if (!std::isfinite(scale) || scale <= 0) return nullptr;
    auto surface = SkSurfaces::Raster(working_info(side, side));
    if (!surface) return nullptr;
    // The projection's uniform scale keeps resolution-dependent drawing at the
    // layer's pixel size; the canvas carries the rest (rotation, skew, tile origin).
    const core::CanvasProjection projection{scale, {}, 1};
    // One-shot raster draw on a paint worker: its caches end with the tile.
    RenderCaches caches;
    const RenderCacheScope bound(caches);
    surface->getCanvas()->concat(detail::sk_matrix({m.a / scale, m.b / scale, m.c / scale, m.d / scale,
                                            m.tx - double(key.x) * side, m.ty - double(key.y) * side}));
    (void)draw_evaluated_scene(*surface->getCanvas(), state->below, side, side, {}, side, side, 1,
                               nullptr, nullptr, nullptr, false, &projection);
    std::vector<std::array<float, 4>> pixels(core::kPaintTilePixels);
    const auto info = SkImageInfo::Make(side, side, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
    const bool read = surface->readPixels(SkPixmap(info, pixels.data(), std::size_t(side) * sizeof(pixels.front())), 0, 0);
    surface.reset();
    if (!read) return nullptr;
    auto out = std::make_shared<core::PaintBackdrop::Pixels>(core::kPaintTilePixels * 4);
    bool drawn = false;
    for (std::size_t i = 0; i < core::kPaintTilePixels; ++i) {
      const float alpha = std::clamp(pixels[i][3], 0.F, 1.F);
      if (alpha <= 0.F) continue;
      drawn = true;
      for (std::size_t c = 0; c < 4; ++c) {
        const float v = c == 3 ? alpha : std::clamp(pixels[i][c], 0.F, alpha);
        (*out)[i * 4 + c] = static_cast<std::uint16_t>(v * 65535.F + .5F);
      }
    }
    return drawn ? std::move(out) : nullptr;
  };
}

}  // namespace vecto::renderer
