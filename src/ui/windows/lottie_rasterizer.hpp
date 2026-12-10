#pragma once
#include "vecto/application/lottie_export.hpp"
#include "../../renderer/skia_output.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include <cmath>
#include <memory>

namespace vecto::ui::windows {
inline core::AppearanceProbeRenderer lottie_appearance_probe() {
  return renderer::make_appearance_renderer();
}
// LOTTIE-007: static effect rasters use the production Final output renderer.
// One renderer is created lazily on the analysis worker that first rasterizes and
// is destroyed with the snapshot/planner on that same worker.
inline application::LottieRasterizer lottie_rasterizer() {
  auto session=std::make_shared<std::unique_ptr<renderer::OutputRenderer>>();
  return [session](const core::EvaluatedScene& scene,core::Rect region,double scale,std::stop_token stop) {
    if(!*session)*session=std::make_unique<renderer::OutputRenderer>();
    const auto width=static_cast<std::uint32_t>(std::llround(region.width*scale));
    const auto height=static_cast<std::uint32_t>(std::llround(region.height*scale));
    auto pixels=(*session)->render(scene,width,height,scale,stop,{region.x,region.y});
    return application::LottieRaster{pixels.width,pixels.height,std::move(pixels.rgba),
        pixels.render_ms,pixels.readback_ms,pixels.gpu_cache_bytes};
  };
}
} // namespace vecto::ui::windows
