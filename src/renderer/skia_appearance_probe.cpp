#include "skia_appearance_probe.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/resource_budget.hpp"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::renderer {
core::AppearanceProbeResult sample_appearance(const core::EvaluatedScene& source,
    std::span<const core::Point> positions) {
  // One-shot raster draw on an evaluation thread: its caches end with it.
  RenderCaches caches;
  const RenderCacheScope bound(caches);
  return sample_appearance_on_context(source, positions, nullptr);
}
core::AppearanceProbeResult sample_appearance_on_context(const core::EvaluatedScene& source,
    std::span<const core::Point> positions, GrDirectContext* context, const core::ResourceBudget* budget) {
  const auto fail = [](std::string text) { return core::AppearanceProbeResult{{}, std::move(text)}; };
  if (positions.empty()) return {};
  if (positions.size() > 65536) return fail("appearance sample budget exceeded");
  if (std::ranges::any_of(source.items, [](const auto& item) { return item.continuous_blend_owner.has_value(); }))
    return fail("continuous Blend appearance is unavailable to the probe");
  double x0=positions.front().x, x1=x0, y0=positions.front().y, y1=y0;
  for (const auto p : positions) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return fail("invalid probe coordinates");
    x0=std::min(x0,p.x);x1=std::max(x1,p.x);y0=std::min(y0,p.y);y1=std::max(y1,p.y);
  }
  // Fixed document-space quality: one texel/unit, coarsened only to fit the
  // bounded 512-square source surface, independent of the viewport camera.
  const double scale=std::min(1.0,507.0/std::max({1.0,x1-x0,y1-y0}));
  x0=std::floor(x0*scale)-2; y0=std::floor(y0*scale)-2;
  const auto width=static_cast<int>(std::ceil(x1*scale-x0)+2);
  const auto height=static_cast<int>(std::ceil(y1*scale-y0)+2);
  if(width<1 || height<1 || width>512 || height>512) return fail("probe surface budget exceeded");
  auto memory = budget ? budget->reserve(std::size_t(width)*height*sizeof(std::array<float,4>),
      "appearance probe pixels") : core::ResourceBudget::Lease{};
  std::vector<std::array<float,4>> pixels(std::size_t(width)*height);
  const auto info=SkImageInfo::Make(width,height,kRGBA_F32_SkColorType,kPremul_SkAlphaType);
  auto surface=context ? SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,working_info(width,height))
      : SkSurfaces::WrapPixels(info,pixels.data(),std::size_t(width)*sizeof(pixels.front()));
  if(!surface) return fail("appearance probe surface is unavailable");
  // Draw the source by reference: full redraw on transparent boards, no scene copy.
  const SceneDrawOverrides overrides{true,core::Color{0,0,0,0}};
  const core::CanvasProjection grid{scale,{-x0,-y0},1};
  const auto metrics=draw_evaluated_scene(*surface->getCanvas(),source,width,height,
      {},width,height,1,nullptr,nullptr,nullptr,false,&grid,&overrides);
  if(metrics.effect_surface_failures || metrics.image_surface_failures ||
      metrics.effect_oversized_clamps || metrics.material_mapping_fallbacks)
    return fail("upstream appearance could not be sampled at probe quality");
  // Only GPU-only source FX take this bounded readback; ordinary paint/FX use
  // raster pixels directly. The evaluator caches source results, never viewport pixels.
  if(context && !surface->readPixels(SkPixmap(info,pixels.data(),std::size_t(width)*sizeof(pixels.front())),0,0))
    return fail("processed source pixels could not be read");
  core::AppearanceProbeResult result;
  result.colors.reserve(positions.size());
  for(const auto p:positions) {
    const double x=p.x*scale-x0-.5,y=p.y*scale-y0-.5;
    const int ix=std::clamp(int(std::floor(x)),0,width-2),iy=std::clamp(int(std::floor(y)),0,height-2);
    const double tx=std::clamp(x-ix,0.0,1.0),ty=std::clamp(y-iy,0.0,1.0);
    std::array<double,4> rgba{};
    for(unsigned c=0;c<4;++c) rgba[c]=std::lerp(
        std::lerp(double(pixels[iy*width+ix][c]),double(pixels[iy*width+ix+1][c]),tx),
        std::lerp(double(pixels[(iy+1)*width+ix][c]),double(pixels[(iy+1)*width+ix+1][c]),tx),ty);
    const double alpha=std::clamp(rgba[3],0.0,1.0);
    result.colors.push_back(alpha>1e-12 ? core::Color{rgba[0]/alpha,rgba[1]/alpha,rgba[2]/alpha,alpha,core::ColorSpace::linear_srgb}
        : core::Color{0,0,0,0});
  }
  return result;
}
}
