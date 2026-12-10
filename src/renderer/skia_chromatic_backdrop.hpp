#pragma once

#include "skia_scene_draw_internal.hpp"
#include "include/core/SkShader.h"
#include "src/core/SkCanvasPriv.h"
#include "src/core/SkDevice.h"
#include "src/core/SkSpecialImage.h"

namespace vecto::renderer::detail {

// Capture the current compositing layer, not the root surface. Ganesh performs
// a bounded GPU copy; no pixels are read back to the CPU.
inline sk_sp<SkShader> capture_chromatic_backdrop(SkCanvas& target, core::Rect bounds,
    double scale, SceneDrawMetrics& metrics, std::optional<core::Rect> sampling_bounds = {}) {
  auto* device = SkCanvasPriv::TopDevice(&target);
  SkMatrix device_to_local;
  if (!device || !device->localToDevice().invert(&device_to_local)) {
    ++metrics.effect_surface_failures;
    return {};
  }
  const auto sample = sampling_bounds.value_or(bounds);
  const auto rect = SkRect::MakeXYWH(float(sample.x), float(sample.y),
                                    float(sample.width), float(sample.height));
  auto subset = device->localToDevice().mapRect(rect).roundOut();
  if (!subset.intersect(SkIRect::MakeWH(device->width(), device->height())))
    return SkShaders::Color(SK_ColorTRANSPARENT);
  auto image = device->snapSpecial(subset, true);
  if (!image) { ++metrics.effect_surface_failures; return {}; }
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
      std::size_t(subset.width()) * std::size_t(subset.height()) * 8U);
  auto to_raster = SkMatrix::Scale(float(scale), float(scale));
  to_raster.preTranslate(float(-bounds.x), float(-bounds.y));
  to_raster.preConcat(device_to_local);
  to_raster.preTranslate(float(subset.left()), float(subset.top()));
  return image->asShader(SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear), to_raster);
}

}  // namespace vecto::renderer::detail
