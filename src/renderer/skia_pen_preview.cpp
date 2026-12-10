#include "skia_scene_draw_internal.hpp"
#include "skia_adapter_conversions.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkMatrix.h"

#include <algorithm>

namespace vecto::renderer::detail {
namespace {

SkPoint physical(const core::CanvasProjection& projection, core::Point world) {
  const auto point = projection.world_to_physical(world);
  return SkPoint::Make(static_cast<float>(point.x), static_cast<float>(point.y));
}

}  // namespace

void draw_pencil_preview(SkCanvas& canvas, const PencilPreviewOverlay& preview,
                         const core::CanvasProjection& projection,
                         double device_scale) {
  if (preview.points.empty()) return;
  const float scale = static_cast<float>(std::max(1.0, device_scale));
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(1.75F * scale);
  paint.setStrokeCap(SkPaint::kRound_Cap);
  paint.setStrokeJoin(SkPaint::kRound_Join);
  if (preview.blob_width > 0) {
    // The overlay is display-referred: show the document color as sRGB, like the result.
    const auto c = core::color_in_space(preview.blob_color, core::ColorSpace::srgb);
    SkPaint blob;
    blob.setAntiAlias(true);
    blob.setColor4f({static_cast<float>(c.red), static_cast<float>(c.green),
                     static_cast<float>(c.blue), static_cast<float>(c.alpha)});
    const auto* item = preview.brush.get();
    const auto* entry = item && item->path && !item->appearance_program.empty()
        ? &item->appearance_program.front() : nullptr;
    if (entry) {
      // The swept brush area the stroke will commit; its overlapping hulls fill nonzero.
      canvas.save();
      canvas.translate(static_cast<float>(projection.offset.x * projection.device_scale),
                       static_cast<float>(projection.offset.y * projection.device_scale));
      const auto physical_scale = static_cast<float>(projection.scale * projection.device_scale);
      canvas.scale(physical_scale, physical_scale);
      canvas.concat(sk_matrix(item->world_matrix));
      SkPathBuilder builder;
      for (const auto& element : item->path->elements) {
        const auto p = [&](unsigned i) {
          return SkPoint::Make(static_cast<float>(element.points[i].x), static_cast<float>(element.points[i].y));
        };
        switch (element.verb) {
          case core::PathVerb::move: builder.moveTo(p(0)); break;
          case core::PathVerb::line: builder.lineTo(p(0)); break;
          case core::PathVerb::quadratic: builder.quadTo(p(0), p(1)); break;
          case core::PathVerb::cubic: builder.cubicTo(p(0), p(1), p(2)); break;
          case core::PathVerb::close: builder.close(); break;
        }
      }
      blob.setStyle(SkPaint::kFill_Style);
      canvas.drawPath(builder.detach(), blob);
      canvas.restore();
    } else {
      // Before the first fit: a dot at the brush size.
      blob.setStyle(SkPaint::kFill_Style);
      canvas.drawCircle(physical(projection, preview.points.back()),
                        static_cast<float>(preview.blob_width * 0.5 * projection.scale * projection.device_scale), blob);
    }
  } else if (preview.brush && !preview.brush->appearance_program.empty()) {
    canvas.save();
    canvas.translate(static_cast<float>(projection.offset.x * projection.device_scale),
                     static_cast<float>(projection.offset.y * projection.device_scale));
    const auto physical_scale = static_cast<float>(projection.scale * projection.device_scale);
    canvas.scale(physical_scale, physical_scale);
    canvas.concat(sk_matrix(preview.brush->world_matrix));
    SceneDrawMetrics metrics;
    (void)draw_path_length_stroke(canvas, *preview.brush, preview.brush->appearance_program.front(), metrics);
    canvas.restore();
  } else if (preview.projected_path) {
    paint.setColor(SkColorSetARGB(235, 99, 180, 255));
    SkPathBuilder builder;
    for (const auto& e : preview.projected_path->elements) {
      const auto p = [&](unsigned i) { return physical(projection, e.points[i]); };
      switch (e.verb) {
        case core::PathVerb::move: builder.moveTo(p(0)); break;
        case core::PathVerb::line: builder.lineTo(p(0)); break;
        case core::PathVerb::quadratic: builder.quadTo(p(0), p(1)); break;
        case core::PathVerb::cubic: builder.cubicTo(p(0), p(1), p(2)); break;
        case core::PathVerb::close: builder.close(); break;
      }
    }
    canvas.drawPath(builder.detach(), paint);
  } else if (preview.points.size() >= 2) {
    paint.setColor(SkColorSetARGB(235, 99, 180, 255));
    SkPathBuilder builder;
    builder.moveTo(physical(projection, preview.points.front()));
    for (std::size_t index = 1; index < preview.points.size(); ++index)
      builder.lineTo(physical(projection, preview.points[index]));
    canvas.drawPath(builder.detach(), paint);
  }
  if (preview.closed && preview.points.size() >= 2) {
    paint.setColor(SkColorSetARGB(255, 71, 190, 125));
    paint.setStrokeWidth(1.25F * scale);
    SkPathBuilder closing;
    closing.moveTo(physical(projection, preview.points.back()));
    closing.lineTo(physical(projection, preview.points.front()));
    canvas.drawPath(closing.detach(), paint);
  }
  if (preview.rope_pointer) {
    paint.setColor(SkColorSetARGB(180, 185, 196, 210));
    paint.setStrokeWidth(1.0F * scale);
    canvas.drawLine(physical(projection, preview.points.back()),
                    physical(projection, *preview.rope_pointer), paint);
  }
  if (!preview.nodes.empty()) {
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    for (const auto node : preview.nodes)
      canvas.drawCircle(physical(projection, node), 6.0F * scale, paint);
  }
}

void draw_pen_preview(SkCanvas& canvas, const PenPreviewOverlay& preview,
                      const core::CanvasProjection& projection,
                      double device_scale) {
  const float scale = static_cast<float>(std::max(1.0, device_scale));
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(1.75F * scale);
  paint.setStrokeCap(SkPaint::kRound_Cap);
  paint.setColor(SkColorSetARGB(255, 99, 180, 255));

  const SkPoint p0 = physical(projection, preview.cubic[0]);
  const SkPoint p1 = physical(projection, preview.cubic[1]);
  const SkPoint p2 = physical(projection, preview.cubic[2]);
  const SkPoint p3 = physical(projection, preview.cubic[3]);
  if (preview.projected_path) {
    SkPathBuilder builder;
    for (const auto& e : preview.projected_path->elements) {
      const auto p = [&](unsigned i) { return physical(projection, e.points[i]); };
      switch (e.verb) {
        case core::PathVerb::move: builder.moveTo(p(0)); break;
        case core::PathVerb::line: builder.lineTo(p(0)); break;
        case core::PathVerb::quadratic: builder.quadTo(p(0), p(1)); break;
        case core::PathVerb::cubic: builder.cubicTo(p(0), p(1), p(2)); break;
        case core::PathVerb::close: builder.close(); break;
      }
    }
    canvas.drawPath(builder.detach(), paint);
  } else if (preview.cubic_segment) {
    SkPathBuilder builder;
    builder.moveTo(p0);
    builder.cubicTo(p1, p2, p3);
    canvas.drawPath(builder.detach(), paint);
  } else if (!preview.inserting && !preview.deleting) {
    canvas.drawLine(p0, p3, paint);
  }

  const auto draw_handle = [&](const std::optional<core::Point>& handle) {
    if (!handle || !preview.marker) return;
    const SkPoint anchor = physical(projection, *preview.marker);
    const SkPoint endpoint = physical(projection, *handle);
    paint.setStrokeWidth(1.0F * scale);
    paint.setColor(SkColorSetARGB(220, 212, 134, 67));
    canvas.drawLine(anchor, endpoint, paint);
    paint.setStyle(SkPaint::kFill_Style);
    paint.setColor(SK_ColorWHITE);
    canvas.drawCircle(endpoint.x(), endpoint.y(), 3.25F * scale, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1.25F * scale);
    paint.setColor(SkColorSetARGB(255, 212, 134, 67));
    canvas.drawCircle(endpoint.x(), endpoint.y(), 3.25F * scale, paint);
  };
  draw_handle(preview.incoming_handle);
  draw_handle(preview.outgoing_handle);

  if (!preview.marker) return;
  const SkPoint marker = physical(projection, *preview.marker);
  paint.setStyle(SkPaint::kFill_Style);
  paint.setColor(SK_ColorWHITE);
  canvas.drawCircle(marker.x(), marker.y(), 5.0F * scale, paint);
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(1.5F * scale);
  paint.setColor(preview.deleting ? SkColorSetARGB(255, 218, 82, 82)
                 : preview.closing ? SkColorSetARGB(255, 71, 190, 125)
                                   : SkColorSetARGB(255, 212, 134, 67));
  canvas.drawCircle(marker.x(), marker.y(), 5.0F * scale, paint);
  if (preview.inserting || preview.deleting) {
    canvas.drawLine(marker.x() - 3.0F * scale, marker.y(),
                    marker.x() + 3.0F * scale, marker.y(), paint);
    if (preview.inserting)
      canvas.drawLine(marker.x(), marker.y() - 3.0F * scale,
                      marker.x(), marker.y() + 3.0F * scale, paint);
  } else if (preview.closing) {
    canvas.drawCircle(marker.x(), marker.y(), 2.0F * scale, paint);
  }
}

}  // namespace vecto::renderer::detail
