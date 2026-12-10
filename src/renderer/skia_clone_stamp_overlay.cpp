#include "skia_clone_stamp_overlay.hpp"
#include "skia_scene_draw_internal.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"

#include <cmath>
#include <utility>

namespace vecto::renderer {
namespace {

SkMatrix local_to_physical(const core::CanvasProjection& projection, const core::AffineTransform& world) {
  const auto at = [&](double x, double y) { return projection.world_to_physical(core::transform_point(world, {x, y})); };
  const auto origin = at(0, 0), x = at(1, 0), y = at(0, 1);
  return SkMatrix::MakeAll(float(x.x - origin.x), float(y.x - origin.x), float(origin.x), float(x.y - origin.y),
                           float(y.y - origin.y), float(origin.y), 0, 0, 1);
}

void draw_preview(SkCanvas& canvas, const core::CanvasProjection& projection, const CloneStampOverlay& stamp) {
  if (stamp.rasters.empty()) return;
  const auto center = projection.world_to_physical(stamp.center);
  const auto rim = projection.world_to_physical({stamp.center.x + stamp.radius, stamp.center.y});
  const float radius = float(std::hypot(rim.x - center.x, rim.y - center.y));
  const auto source = projection.world_to_physical(stamp.source);
  SkAutoCanvasRestore restore(&canvas, true);
  canvas.clipPath(SkPath::Circle(float(center.x), float(center.y), radius), true);
  // One group, so overlapping rasters fade together. The layer is only the brush's size.
  // Rasters draw in the linear working space but overlays land after the display transform,
  // so the group encodes on the way out. 16-bit, because linear in 8 bits would band.
  const auto bounds = SkRect::MakeLTRB(float(center.x) - radius, float(center.y) - radius,
                                       float(center.x) + radius, float(center.y) + radius);
  SkPaint group;
  group.setAlphaf(float(stamp.opacity));
  group.setColorFilter(SkColorFilters::LinearToSRGBGamma());
  canvas.saveLayer(SkCanvas::SaveLayerRec(&bounds, &group, SkCanvas::kF16ColorType));
  // Whatever the source holds is seen where it would land.
  const auto shift = SkMatrix::Translate(float(center.x - source.x), float(center.y - source.y));
  SceneDrawMetrics metrics;
  for (const auto& raster : stamp.rasters) {
    core::DrawItem item;
    item.owner = raster.owner;
    item.source = raster.source;
    item.image_key = raster.image_key;
    item.image_pixels = raster.image;
    item.paint_raster = raster.paint;
    item.raster_warp = raster.warp;
    item.local_bounds = raster.local_bounds;
    item.image_pending = true;  // nothing, not the missing-image placeholder, until it is resident
    SkAutoCanvasRestore item_restore(&canvas, true);
    canvas.concat(shift);
    canvas.concat(local_to_physical(projection, raster.world_matrix));
    if (!detail::draw_paint_raster(canvas, item, metrics)) detail::draw_linked_image(canvas, item, metrics);
  }
}

// Light on dark, so the marker reads over artwork of any color in every theme.
void draw_marker(SkCanvas& canvas, const core::CanvasProjection& projection, core::Point source, double device_scale) {
  const auto at = projection.world_to_physical(source);
  const float x = float(at.x), y = float(at.y);
  const float half = float(9.0 * device_scale);
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  for (const auto& [color, width] : {std::pair{SkColorSetARGB(200, 0, 0, 0), 3.0}, std::pair{SK_ColorWHITE, 1.25}}) {
    paint.setColor(color);
    paint.setStrokeWidth(float(width * device_scale));
    canvas.drawLine(x - half, y, x + half, y, paint);
    canvas.drawLine(x, y - half, x, y + half, paint);
  }
}

}  // namespace

void draw_clone_stamp_overlay(SkCanvas& canvas, const core::CanvasProjection& projection,
                              const CanvasOverlay& overlay, double device_scale) {
  if (!overlay.clone_stamp) return;
  draw_preview(canvas, projection, *overlay.clone_stamp);
  draw_marker(canvas, projection, overlay.clone_stamp->source, device_scale);
}

}  // namespace vecto::renderer
