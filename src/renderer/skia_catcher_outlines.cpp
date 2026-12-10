#include "skia_catcher_outlines.hpp"
#include "skia_working_color.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkDashPathEffect.h"

#include <vector>

namespace vecto::renderer {
void draw_catcher_outlines(SkCanvas& canvas, const core::CanvasProjection& projection, const CanvasOverlay& overlay,
                           double device_scale) {
  if (overlay.catcher_outlines.empty() && overlay.light_outlines.empty()) return;
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  const auto scale = static_cast<float>(device_scale);
  const float dash[]{6 * scale, 4 * scale};
  const auto dashed = SkDashPathEffect::Make(dash, 0);
  for (const auto& outline : overlay.catcher_outlines) {
    SkPathBuilder quad;
    for (std::size_t i = 0; i < outline.corners.size(); ++i) {
      const auto p = projection.world_to_physical(outline.corners[i]);
      const SkPoint point{static_cast<float>(p.x), static_cast<float>(p.y)};
      if (i) quad.lineTo(point);
      else quad.moveTo(point);
    }
    quad.close();
    const auto path = quad.detach();
    paint.setStrokeWidth((outline.selected ? 1.5F : 1.0F) * scale);
    paint.setPathEffect(outline.selected ? nullptr : dashed);
    paint.setColor4f(sk_color(outline.selected ? overlay.background_palette.catcher_outline_selected
                                         : overlay.background_palette.catcher_outline));
    canvas.drawPath(path, paint);
  }
  // Area lights: a solid outline with the aim line of their emission axis.
  paint.setPathEffect(nullptr);
  const auto physical = [&](core::Point p) {
    const auto mapped = projection.world_to_physical(p);
    return SkPoint{static_cast<float>(mapped.x), static_cast<float>(mapped.y)};
  };
  for (const auto& outline : overlay.light_outlines) {
    SkPathBuilder shape;
    for (std::size_t i = 0; i < outline.corners.size(); ++i) {
      if (i) shape.lineTo(physical(outline.corners[i]));
      else shape.moveTo(physical(outline.corners[i]));
    }
    shape.close();
    shape.moveTo(physical(outline.aim[0]));
    shape.lineTo(physical(outline.aim[1]));
    paint.setStrokeWidth((outline.selected ? 1.5F : 1.0F) * scale);
    paint.setColor4f(sk_color(outline.selected ? overlay.background_palette.light_outline_selected
                                               : overlay.background_palette.light_outline));
    canvas.drawPath(shape.detach(), paint);
  }
}

void draw_camera_gizmos(SkCanvas& canvas, const core::CanvasProjection& projection, const CanvasOverlay& overlay,
                        double device_scale) {
  if (overlay.camera_gizmos.empty()) return;
  const auto scale = static_cast<float>(device_scale);
  const auto physical = [&](core::Point p) {
    const auto mapped = projection.world_to_physical(p);
    return SkPoint{static_cast<float>(mapped.x), static_cast<float>(mapped.y)};
  };
  const auto segments = [&](const std::vector<std::array<core::Point, 2>>& lines) {
    SkPathBuilder path;
    for (const auto& line : lines) {
      path.moveTo(physical(line[0]));
      path.lineTo(physical(line[1]));
    }
    return path.detach();
  };
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  const float dash[]{5 * scale, 4 * scale};
  const auto dashed = SkDashPathEffect::Make(dash, 0);
  for (const auto& gizmo : overlay.camera_gizmos) {
    const auto color = gizmo.selected ? overlay.background_palette.camera_gizmo_selected
                                      : overlay.background_palette.camera_gizmo;
    // The field of view: thin and a little fainter than the body, so the camera itself reads first.
    auto faint = color;
    faint.alpha *= 0.75;
    paint.setStrokeWidth((gizmo.selected ? 1.25F : 1.0F) * scale);
    paint.setColor4f(sk_color(faint));
    canvas.drawPath(segments(gizmo.frustum), paint);
    // The focus plane, dashed: a distance the lens is set to, not an edge of what it sees.
    paint.setPathEffect(dashed);
    canvas.drawPath(segments(gizmo.focus), paint);
    paint.setPathEffect(nullptr);
    paint.setStrokeWidth((gizmo.selected ? 1.75F : 1.25F) * scale);
    paint.setColor4f(sk_color(color));
    canvas.drawPath(segments(gizmo.body), paint);
    paint.setStrokeWidth(1.0F * scale);
    canvas.drawPath(segments(gizmo.crosshair), paint);
    // The focus handle: a small white disc with a dark rim, white in every theme so it reads as
    // the one thing to grab (shown only while its camera is selected).
    if (gizmo.selected && gizmo.focus_center) {
      const auto centre = physical(*gizmo.focus_center);
      const float radius = (gizmo.focus_handle_active ? 5.5F : 4.5F) * scale;
      SkPaint disc;
      disc.setAntiAlias(true);
      disc.setColor4f(sk_color(core::Color{255, 255, 255, 255}));
      canvas.drawCircle(centre, radius, disc);
      disc.setStyle(SkPaint::kStroke_Style);
      disc.setStrokeWidth(1.0F * scale);
      disc.setColor4f(sk_color(overlay.background_palette.tracking_backing));
      canvas.drawCircle(centre, radius, disc);
    }
  }
}

void draw_selected_splat_points(SkCanvas& canvas, const core::CanvasProjection& projection, const CanvasOverlay& overlay,
                                double device_scale) {
  if (overlay.selected_splat_points.empty()) return;
  std::vector<SkPoint> dots;
  dots.reserve(overlay.selected_splat_points.size());
  for (const auto& point : overlay.selected_splat_points) {
    const auto mapped = projection.world_to_physical(point);
    dots.push_back({static_cast<float>(mapped.x), static_cast<float>(mapped.y)});
  }
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeCap(SkPaint::kRound_Cap);
  paint.setStrokeWidth(3 * static_cast<float>(device_scale));
  paint.setColor4f(sk_color(overlay.background_palette.catcher_outline_selected));
  canvas.drawPoints(SkCanvas::kPoints_PointMode, dots, paint);
}
}  // namespace vecto::renderer
