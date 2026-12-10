#include "skia_solid_artwork.hpp"
#include "linux/linux_vulkan_context.hpp"
#include "skia_scene_draw.hpp"
#include "include/core/SkCanvas.h"
#include <algorithm>
#include <cmath>

namespace vecto::renderer {
std::optional<linux_platform::ExportedArtwork> render_solid_artwork(
    const core::EvaluatedScene& scene, core::Point origin, double scale, unsigned width, unsigned height,
    bool background, std::string& error, core::AffineTransform artwork_from_world) {
  if (!width || !height || width>kSolidArtworkMaxSide || height>kSolidArtworkMaxSide || !(scale>0) || !std::isfinite(scale)) {
    error="Empty artwork plane"; return std::nullopt;
  }
  const auto shared=linux_platform::shared_canvas_context(error);
  if (!shared) return std::nullopt;
  return linux_platform::render_exported_artwork(width,height,[&](SkCanvas& canvas) {
    const RenderCacheScope caches(shared->caches);
    const core::CanvasProjection grid{scale,{-origin.x*scale,-origin.y*scale},1};
    SceneDrawOverrides overrides;
    overrides.full_redraw=true;overrides.artwork_from_world=artwork_from_world;
    if (!background) overrides.artboard_color=core::Color{0,0,0,0};
    (void)draw_evaluated_scene(canvas,scene,width,height,{},width,height,1,nullptr,nullptr,nullptr,false,&grid,&overrides);
  },error);
}
}
