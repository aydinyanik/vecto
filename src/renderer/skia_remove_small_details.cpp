#include "skia_remove_small_details.hpp"
#include "remove_small_details_compute.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

namespace vecto::renderer::detail {
namespace {
sk_sp<SkShader> raw(const sk_sp<SkImage>& image) {
  return image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kLinear));
}
}
sk_sp<SkShader> remove_small_details_shader(SkSurface& target,const core::EvaluatedEffect& effect,core::Rect,
    double scale,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  const auto& settings=effect.remove_small_details;
  if (settings.maximum_area<=0) return raw(input);
  const int width=input->width(),height=input->height();
  auto* context=target.recordingContext();
  // The compute transfer reads RGBA F16 textures; other inputs are copied once.
  auto current=input;
  if (!input->isTextureBacked() || input->colorType()!=kRGBA_F16_SkColorType) {
    auto copy=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,working_info(width,height));
    if (!copy) return nullptr;
    ++metrics.effect_surface_allocations;
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(raw(input));
    copy->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
    current=copy->makeImageSnapshot();
  }
  // The compute adapters write top-left rows; request that origin explicitly.
  auto surface=SkSurfaces::RenderTarget(context,skgpu::Budgeted::kYes,working_info(width,height),
      0,kTopLeft_GrSurfaceOrigin,nullptr);
  if (!current || !surface) return nullptr;
  ++metrics.effect_surface_allocations;
  const auto dispatch=remove_small_details_dispatch(width,height,scale,settings);
  if (!remove_small_details_compute(*surface,current,dispatch)) return nullptr;
  metrics.draw_calls+=remove_small_details_phases(dispatch).size();
  return raw(surface->makeImageSnapshot());
}
}
