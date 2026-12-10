#include "skia_fx_reference.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_adapter_conversions.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include <algorithm>

namespace vecto::renderer::detail {
bool draw_fx_reference(SkSurface& surface, const core::EvaluatedEffect& effect,
                       core::AffineTransform world, core::Rect bounds, double scale,
                       SceneDrawMetrics& metrics) {
  const auto to_owner = core::inverse(world);
  if (!effect.fx_reference_scene || !to_owner) return false;
  auto& canvas = *surface.getCanvas();
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.scale(float(scale), float(scale));
  canvas.translate(float(-bounds.x), float(-bounds.y));
  canvas.concat(sk_matrix(*to_owner));
  core::CanvasProjection projection; projection.scale = 1; projection.device_scale = 1;
  const auto result = draw_evaluated_scene(canvas, *effect.fx_reference_scene,
      surface.width(), surface.height(), {}, surface.width(), surface.height(), 1,
      nullptr, nullptr, nullptr, false, &projection);
  metrics.gpu_readbacks += result.gpu_readbacks;
  accumulate_quality_failures(metrics, result);
  metrics.effect_surface_allocations += result.effect_surface_allocations;
  metrics.effect_stages += result.effect_stages;
  metrics.draw_calls += result.draw_calls;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes, result.largest_effect_surface_bytes);
  return true;
}
}
