#pragma once

#include "skia_scene_draw_internal.hpp"
#include "skia_blend_mode.hpp"
#include "skia_mesh_stroke.hpp"
#include "skia_adapter_conversions.hpp"
#include "vecto/core/particle_output.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/effects/SkDashPathEffect.h"
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {

inline void draw_appearance_layer(SkCanvas& canvas,
    const core::EvaluatedAppearanceLayer& layer, const core::DrawItem& item,
    SkPaint& paint, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  if (!layer.path) return;
  SkAutoCanvasRestore restore(&canvas, true);
  if (layer.clip_to_result)
    canvas.clipPath(cached_sk_path(item.path, metrics), artwork_antialias());
  canvas.concat(sk_matrix(layer.replay_transform));
  paint.setPathEffect(nullptr);
  // Callers share this paint across layers and items; never leak a dash to them.
  struct ClearPathEffect final {
    SkPaint& paint;
    ~ClearPathEffect() { paint.setPathEffect(nullptr); }
  } clear_path_effect{paint};
  if (layer.kind == core::AppearanceEntryKind::stroke) {
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<SkScalar>(layer.stroke_width *
        (layer.stroke_alignment == core::StrokeAlignment::center ? 1.0 : 2.0)));
    paint.setStrokeCap(sk_stroke_cap(layer.stroke_cap));
    paint.setStrokeJoin(sk_stroke_join(layer.stroke_join));
    paint.setStrokeMiter(static_cast<SkScalar>(layer.miter_limit));
    if (!layer.dash_pattern.empty()) {
      // Same dash contract as ordinary entries: an odd pattern repeats once.
      std::vector<SkScalar> intervals;
      intervals.reserve(layer.dash_pattern.size() * 2U);
      for (const auto part : layer.dash_pattern)
        intervals.push_back(static_cast<SkScalar>(part));
      if ((intervals.size() & 1U) != 0U) {
        const std::size_t count = intervals.size();
        for (std::size_t index = 0; index < count; ++index) {
          const auto value = intervals[index];
          intervals.push_back(value);
        }
      }
      paint.setPathEffect(SkDashPathEffect::Make(
          SkSpan<const SkScalar>(intervals.data(), intervals.size()),
          static_cast<SkScalar>(layer.dash_offset)));
    }
    // Match ordinary entry alignment, in the replayed path's local space.
    if (layer.stroke_alignment != core::StrokeAlignment::center &&
        !item.independent_stroke_contours)
      canvas.clipPath(cached_sk_path(layer.path, metrics),
          layer.stroke_alignment == core::StrokeAlignment::inside
              ? SkClipOp::kIntersect : SkClipOp::kDifference, artwork_antialias());
  } else paint.setStyle(SkPaint::kFill_Style);
  apply_material_paint(layer, item, canvas, paint, quality, metrics);
  apply_blend_mode(paint, layer.blend_mode);
  paint.setAlphaf(paint.getAlphaf() * static_cast<float>(
      (item.stale ? 0.55 : 1.0) * layer.opacity * core::particle_paint_opacity(item)));
  const auto* topology = item.independent_stroke_contours && !layer.clip_to_result &&
      item.path && item.path->elements.size() == layer.path->elements.size()
      ? &cached_sk_path(item.path, metrics) : nullptr;
  if (layer.kind == core::AppearanceEntryKind::stroke &&
      draw_mesh_stroke(canvas, cached_sk_path(layer.path, metrics),
          paint, layer.stroke_alignment, item.independent_stroke_contours, metrics, topology)) return;
  draw_material_mesh_or_path(canvas,
      layer.kind == core::AppearanceEntryKind::fill ? layer.material_mesh.get() : nullptr,
      layer.path, paint, metrics);
}

}  // namespace vecto::renderer::detail
