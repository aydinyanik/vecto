#pragma once

#include "skia_scene_draw_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathUtils.h"
#include "skia_artwork_antialias.hpp"

namespace vecto::renderer::detail {

// The area frame clips layout, not the outward footprint of its appearance.
// Work in item-local coordinates, including when the frame has been deformed.
inline void apply_item_clip(SkCanvas& canvas, const core::DrawItem& item,
                            SceneDrawMetrics& metrics,
                            const core::EvaluatedAppearanceEntry* entry = nullptr) {
  double outset = 0.0;
  if (item.text_layout && entry && entry->kind == core::AppearanceEntryKind::stroke &&
      entry->stroke_alignment != core::StrokeAlignment::inside) {
    outset = core::stroke_outward_extent(*entry);
    if(entry->brush_coverage && item.path) {
      const auto a=item.path->bounds,b=entry->brush_coverage->bounds;
      outset=std::max({outset,a.x-b.x,a.y-b.y,b.x+b.width-a.x-a.width,b.y+b.height-a.y-a.height});
    }
  }
  if (item.local_clip_path) {
    const auto& path = cached_sk_path(item.local_clip_path, metrics);
    SkRect rectangle;
    if (outset > 0.0 && path.isRect(&rectangle)) {
      rectangle.outset(static_cast<float>(outset), static_cast<float>(outset));
      canvas.clipRect(rectangle, artwork_antialias());
    } else if (outset > 0.0) {
      SkPaint expansion;
      expansion.setStyle(SkPaint::kStrokeAndFill_Style);
      expansion.setStrokeWidth(static_cast<float>(outset * 2.0));
      expansion.setStrokeJoin(SkPaint::kRound_Join);
      canvas.clipPath(skpathutils::FillPathWithPaint(path, expansion), artwork_antialias());
    } else {
      canvas.clipPath(path, artwork_antialias());
    }
  } else if (item.local_clip) {
    auto rectangle = SkRect::MakeXYWH(static_cast<float>(item.local_clip->x),
        static_cast<float>(item.local_clip->y), static_cast<float>(item.local_clip->width),
        static_cast<float>(item.local_clip->height));
    rectangle.outset(static_cast<float>(outset), static_cast<float>(outset));
    canvas.clipRect(rectangle);
  }
}

} // namespace vecto::renderer::detail
