#include "vignette_overlay.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkPathMeasure.h"
#include "include/core/SkStrokeRec.h"
#include "include/effects/SkCornerPathEffect.h"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>
namespace vecto::renderer {
void draw_vignette_overlay(SkCanvas& canvas, const VignetteOverlay& guide, const core::CanvasProjection& projection,
    const CanvasBackgroundPalette& palette, double device_scale) {
  if (!guide.contour) return;
  auto path = detail::sk_path(*guide.contour);
  // Use the same rounded path as the contour mask. The ruler is a single local
  // normal sample; spatial Fields are inspected on the shaded surface itself.
  if (guide.settings.roundness > 0) {
    auto rounding = SkCornerPathEffect::Make(float(guide.settings.roundness));
    SkPathBuilder rounded; SkStrokeRec stroke(SkStrokeRec::kFill_InitStyle);
    if (rounding && rounding->filterPath(&rounded, path, &stroke, nullptr, SkMatrix::I())) path = rounded.detach();
  }
  const auto physical = [&](core::Point point) { return projection.world_to_physical(core::transform_point(guide.to_world, point)); };
  const auto origin = physical({0,0}), x = physical({1,0}), y = physical({0,1});
  const auto matrix = SkMatrix::MakeAll(float(x.x-origin.x),float(y.x-origin.x),float(origin.x),
      float(x.y-origin.y),float(y.y-origin.y),float(origin.y),0,0,1);
  SkPaint paint; paint.setAntiAlias(true); paint.setStyle(SkPaint::kStroke_Style);
  const auto draw_path = [&](core::Color color, double width) {
    paint.setColor4f(working_color(color)); paint.setStrokeWidth(float(width*device_scale));
    canvas.drawPath(path.makeTransform(matrix),paint);
  };
  draw_path(palette.tracking_backing, 3); draw_path(palette.tracking_point, 1);
  SkPathMeasure measure(path, false); SkPoint position; SkVector tangent;
  if (!measure.getPosTan(measure.getLength() * .25f, &position, &tangent)) return;
  core::Point normal{tangent.y(), -tangent.x()};
  if (path.contains(position.x()+float(normal.x),position.y()+float(normal.y))) { normal.x=-normal.x; normal.y=-normal.y; }
  const auto& s=guide.settings;
  const double offset=s.direction==core::VignetteDirection::inwards ? -s.offset : s.offset;
  const double start=offset+(s.direction==core::VignetteDirection::inwards ? -s.radius : s.direction==core::VignetteDirection::centered ? -s.radius*.5 : 0);
  const auto point=[&](double distance) { const auto p=physical({position.x()+normal.x*distance,position.y()+normal.y*distance}); return SkPoint::Make(float(p.x),float(p.y)); };
  const auto line=[&](SkPoint a,SkPoint b,core::Color color,double width) {
    paint.setColor4f(working_color(color));paint.setStrokeWidth(float(width*device_scale));canvas.drawLine(a,b,paint);
  };
  line(point(0),point(offset),palette.tracking_backing,4);
  line(point(start),point(start+s.radius),palette.tracking_backing,4);
  line(point(0),point(offset),palette.tracking_older,2);
  line(point(start),point(start+s.radius),palette.tracking_point,2);
  for (const double distance : {0.,offset,start,start+s.radius}) {
    paint.setStyle(SkPaint::kFill_Style);paint.setColor4f(working_color(palette.tracking_backing));canvas.drawCircle(point(distance),float(3*device_scale),paint);
    paint.setColor4f(working_color(palette.tracking_point));canvas.drawCircle(point(distance),float(1.5*device_scale),paint);
  }
}
}
