// A selected graph node's canvas handles (docs/features/procedural-materials.md, section 6.3),
// drawn with the shared parameter-handle glyphs and the primitive handles' guide colour.
#include "skia_scene_draw_internal.hpp"
#include "skia_parameter_handle.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>

namespace vecto::renderer::detail {

void draw_graph_node_handles(SkCanvas& canvas, const core::CanvasProjection& projection,
                             const CanvasOverlay& overlay, double device_scale) {
  const SkColor accent = SkColorSetRGB(212, 134, 67);
  SkPaint guide;
  guide.setAntiAlias(true);
  guide.setStyle(SkPaint::kStroke_Style);
  guide.setStrokeWidth(static_cast<float>(device_scale));
  guide.setColor(SkColorSetARGB(190, 212, 134, 67));
  for (const auto& points : overlay.graph_node_guides) {
    if (points.size() < 2) continue;
    SkPathBuilder path;
    const auto first = projection.world_to_physical(points.front());
    path.moveTo(static_cast<float>(first.x), static_cast<float>(first.y));
    for (std::size_t index = 1; index < points.size(); ++index) {
      const auto point = projection.world_to_physical(points[index]);
      path.lineTo(static_cast<float>(point.x), static_cast<float>(point.y));
    }
    canvas.drawPath(path.detach(), guide);
  }
  const auto count = std::min(overlay.graph_node_handles.size(), overlay.graph_node_symbols.size());
  // The hovered glyph is drawn last, so it stays readable where handles overlap.
  for (int pass = 0; pass < 2; ++pass) {
    for (std::size_t index = 0; index < count; ++index) {
      const bool hovered = overlay.graph_node_hovered_handle == index + 1;
      if (hovered != (pass == 1)) continue;
      const auto point = projection.world_to_physical(overlay.graph_node_handles[index]);
      const auto center = SkPoint::Make(static_cast<float>(point.x), static_cast<float>(point.y));
      draw_parameter_handle(canvas, center, overlay.graph_node_symbols[index], device_scale,
                            hovered ? accent : SK_ColorWHITE, accent);
    }
  }
}

}  // namespace vecto::renderer::detail
