#include "skia_graph_image_source.hpp"

#include "skia_adapter_conversions.hpp"
#include "skia_scene_draw_internal.hpp"

#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/object_image_effect.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"

#include <algorithm>

namespace vecto::renderer::detail {
namespace {

// Rec. 709 luminance weights, applied to the working channels.
constexpr float kLumaRed = 0.2126F;
constexpr float kLumaGreen = 0.7152F;
constexpr float kLumaBlue = 0.0722F;

// The grey a Channel reads from an (unpremultiplied) pixel. Alpha keeps full opacity; Luma
// keeps the pixel's alpha, so drawn over black it gives luminance times coverage.
sk_sp<SkColorFilter> channel_filter(core::ObjectImageChannel channel) {
  if (channel == core::ObjectImageChannel::alpha) {
    const float matrix[20] = {0, 0, 0, 1, 0,
                              0, 0, 0, 1, 0,
                              0, 0, 0, 1, 0,
                              0, 0, 0, 0, 1};
    return SkColorFilters::Matrix(matrix);
  }
  const float matrix[20] = {kLumaRed, kLumaGreen, kLumaBlue, 0, 0,
                            kLumaRed, kLumaGreen, kLumaBlue, 0, 0,
                            kLumaRed, kLumaGreen, kLumaBlue, 0, 0,
                            0,        0,          0,         1, 0};
  return SkColorFilters::Matrix(matrix);
}

// Owner-local to raster pixels.
void enter_raster(SkCanvas& canvas, core::Rect bounds, double scale) {
  canvas.scale(static_cast<float>(scale), static_cast<float>(scale));
  canvas.translate(static_cast<float>(-bounds.x), static_cast<float>(-bounds.y));
}

}  // namespace

bool draw_graph_image_source(SkSurface& surface, const core::EvaluatedEffect& source, core::Rect bounds, double scale,
                             SceneDrawMetrics& metrics) {
  auto& canvas = *surface.getCanvas();
  if (source.image_source_scene) {
    SkAutoCanvasRestore restore(&canvas, true);
    enter_raster(canvas, bounds, scale);
    canvas.concat(sk_matrix(source.image_source_to_owner));
    core::CanvasProjection projection;
    projection.scale = 1;
    projection.device_scale = 1;
    const auto result = draw_evaluated_scene(canvas, *source.image_source_scene, surface.width(), surface.height(), {},
                                             surface.width(), surface.height(), 1, nullptr, nullptr, nullptr, false,
                                             &projection);
    metrics.gpu_readbacks += result.gpu_readbacks;
    accumulate_quality_failures(metrics, result);
    metrics.effect_surface_allocations += result.effect_surface_allocations;
    metrics.effect_stages += result.effect_stages;
    metrics.draw_calls += result.draw_calls;
    metrics.largest_effect_surface_bytes = std::max(metrics.largest_effect_surface_bytes,
                                                    result.largest_effect_surface_bytes);
  }
  const auto channel = source.type == core::EffectType::object_image ? source.object_image.channel
                                                                      : core::ObjectImageChannel::rgba;
  if (channel == core::ObjectImageChannel::rgba) return true;
  // A data channel: an opaque grey image across the source's frame.
  const auto drawn = surface.makeImageSnapshot();
  if (!drawn) return false;
  canvas.clear(SK_ColorTRANSPARENT);
  SkAutoCanvasRestore restore(&canvas, true);
  const auto frame = source.image_source_bounds;
  const auto left = static_cast<float>((frame.x - bounds.x) * scale);
  const auto top = static_cast<float>((frame.y - bounds.y) * scale);
  const auto rect = SkRect::MakeXYWH(left, top, static_cast<float>(frame.width * scale),
                                     static_cast<float>(frame.height * scale));
  canvas.clipRect(rect, true);
  SkPaint black;
  black.setColor(SK_ColorBLACK);
  canvas.drawRect(rect, black);
  SkPaint grey;
  grey.setColorFilter(channel_filter(channel));
  canvas.drawImage(drawn, 0, 0, SkSamplingOptions{}, &grey);
  metrics.draw_calls += 2;
  return true;
}

}  // namespace vecto::renderer::detail
