#include "skia_scene_draw_internal.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkDashPathEffect.h"

#include <algorithm>

namespace vecto::renderer {

void draw_shape_builder_overlay(SkCanvas& canvas, const core::CanvasProjection& projection,
                                const CanvasOverlay& overlay) {
  canvas.save();
  canvas.translate(static_cast<float>(projection.offset.x * projection.device_scale),
                   static_cast<float>(projection.offset.y * projection.device_scale));
  canvas.scale(static_cast<float>(projection.scale * projection.device_scale),
               static_cast<float>(projection.scale * projection.device_scale));
  const bool red = overlay.shape_builder_subtracting ||
      overlay.shape_builder_mode == core::ShapeBuilderMode::erase;
  const bool teal = !red && overlay.shape_builder_mode == core::ShapeBuilderMode::create;
  const double view_scale = std::max(1.0e-9, projection.scale);
  SkPaint paint;
  paint.setAntiAlias(true);
  for (const auto& region : overlay.shape_builder_regions) {
    if (!region.geometry) continue;
    const SkPath path = detail::sk_path(*region.geometry);
    const bool subtracting = overlay.shape_builder_subtracting;
    const int alpha = region.active ? (subtracting ? 51 : 46)
                                    : (subtracting ? 38 : 31);
    const SkColor fill_rgb = subtracting ? SkColorSetRGB(232, 79, 79)
        : red ? SkColorSetRGB(239, 68, 68)
        : teal ? SkColorSetRGB(45, 212, 191) : SkColorSetRGB(59, 130, 246);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setPathEffect(nullptr);
    paint.setColor(SkColorSetARGB(alpha, SkColorGetR(fill_rgb),
                                  SkColorGetG(fill_rgb), SkColorGetB(fill_rgb)));
    canvas.drawPath(path, paint);
    if (region.active) {
      canvas.save();
      canvas.clipPath(path, true);
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>(2.0 / view_scale));
      paint.setColor(red ? SkColorSetARGB(219, 245, 104, 104)
          : teal ? SkColorSetARGB(219, 78, 211, 184)
                 : SkColorSetARGB(224, 91, 158, 255));
      const double spacing = 8.0 / view_scale;
      const auto& bounds = region.geometry->bounds;
      std::size_t count{};
      for (double x = bounds.x - bounds.height;
           x <= bounds.x + bounds.width && count < 1024; x += spacing, ++count)
        canvas.drawLine(static_cast<float>(x),
                        static_cast<float>(bounds.y + bounds.height),
                        static_cast<float>(x + bounds.height),
                        static_cast<float>(bounds.y), paint);
      canvas.restore();
    }
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>((region.active ? 2.0 : 1.5) / view_scale));
    paint.setColor(red ? SkColorSetARGB(250, 255, 116, 116)
        : teal ? SkColorSetARGB(250, 79, 222, 190)
               : SkColorSetARGB(250, 139, 92, 246));
    if (region.active) {
      const SkScalar intervals[]{static_cast<SkScalar>(6.0 / view_scale),
                                 static_cast<SkScalar>(4.0 / view_scale)};
      paint.setPathEffect(SkDashPathEffect::Make(
          SkSpan<const SkScalar>(intervals, 2), 0.0F));
    } else paint.setPathEffect(nullptr);
    canvas.drawPath(path, paint);
  }
  canvas.restore();
}

}  // namespace vecto::renderer
