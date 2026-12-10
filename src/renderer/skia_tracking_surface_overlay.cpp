#include "skia_tracking_overlay.hpp"
#include "canvas_background_palette.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::renderer {
namespace {
core::Color surface_color(const CanvasBackgroundPalette& palette, TrackingMarkerState state) {
  switch (state) {
    case TrackingMarkerState::lost: return palette.tracking_lost;
    case TrackingMarkerState::older: return palette.tracking_older;
    case TrackingMarkerState::disabled: { auto color = palette.tracking_point; color.alpha = .42; return color; }
    case TrackingMarkerState::excluded: { auto color = palette.tracking_point; color.alpha = .3; return color; }
    case TrackingMarkerState::tracked: break;
  }
  return palette.tracking_point;
}
// Two passes per path: a dark halo under a theme-hued stroke, as point markers.
void stroke(SkCanvas& canvas, const SkPath& path, core::Color color, const CanvasBackgroundPalette& palette, float width, float scale) {
  if (path.isEmpty()) return;
  SkPaint paint; paint.setAntiAlias(true); paint.setStyle(SkPaint::kStroke_Style);
  paint.setStrokeWidth(float((width + 2.5f) * scale)); paint.setColor4f(sk_color(palette.tracking_backing)); canvas.drawPath(path, paint);
  paint.setStrokeWidth(float(width * scale)); paint.setColor4f(sk_color(color)); canvas.drawPath(path, paint);
}
} // namespace
void draw_tracking_surfaces(SkCanvas& canvas, const TrackingOverlay& overlay, const core::CanvasProjection& projection,
    const CanvasBackgroundPalette& palette, double device_scale) {
  if (overlay.surfaces.empty() && overlay.picks.empty()) return;
  const auto scale = float(device_scale);
  const auto device = [&](core::Point p) { const auto q = projection.world_to_physical(p); return SkPoint::Make(float(q.x), float(q.y)); };
  // A world-space polyline sampled in world space (a quad's edges and grid lines are straight in
  // the footage; the canvas projection is affine in 2D views).
  const auto dashed = [&](SkPathBuilder& path, const std::vector<core::Point>& polygon, float dash) {
    for (std::size_t i = 0; i < polygon.size(); ++i) {
      const auto a = device(polygon[i]), b = device(polygon[(i + 1) % polygon.size()]);
      const auto length = SkPoint::Distance(a, b);
      const int count = std::max(1, int(length / (dash * scale)));
      for (int d = 0; d < count; d += 2) {
        path.moveTo(a + (b - a) * (float(d) / float(count)));
        path.lineTo(a + (b - a) * (float(std::min(d + 1, count)) / float(count)));
      }
    }
  };
  for (const auto& surface : overlay.surfaces) {
    const auto color = surface_color(palette, surface.state);
    const auto& q = surface.corners;
    SkPathBuilder edges, region, exclusion, grid, handles, vertices;
    const bool excluded = surface.state == TrackingMarkerState::excluded;
    const bool curved = !surface.curves.empty() && surface.curves.front().size() >= 3;
    if (excluded) dashed(edges, curved ? surface.curves.front() : std::vector<core::Point>{q.begin(), q.end()}, 5);
    else if (curved) {
      const auto& boundary = surface.curves.front();
      edges.moveTo(device(boundary[0])); for (std::size_t i = 1; i < boundary.size(); ++i) edges.lineTo(device(boundary[i])); edges.close();
    } else { edges.moveTo(device(q[0])); for (int i = 1; i < 4; ++i) edges.lineTo(device(q[std::size_t(i)])); edges.close(); }
    if (!surface.outline) {
      if (surface.region.size() >= 3) dashed(region, surface.region, 4);
      if (surface.exclusion.size() >= 3) dashed(exclusion, surface.exclusion, 2.5f);
      // Interior grid: the plane's lines of constant u and v through its homography (straight, spaced
      // by perspective; world-space corners suffice, the canvas projection is affine), to judge
      // interior alignment.
      if (surface.grid && curved)
        for (std::size_t c = 1; c < surface.curves.size(); ++c) {
          const auto& line = surface.curves[c];
          if (line.size() < 2) continue;
          grid.moveTo(device(line[0])); for (std::size_t i = 1; i < line.size(); ++i) grid.lineTo(device(line[i]));
        }
      else if (surface.grid)
        for (const auto& [a, b] : core::surface_grid_lines(q, 4)) { grid.moveTo(device(a)); grid.lineTo(device(b)); }
      // Corner handles (squares) and the top-left corner's orientation tick.
      const auto h = float((surface.handles ? kTrackingCornerHalf : 2.25) * device_scale);
      for (const auto& corner : q) {
        const auto c = device(corner);
        handles.addRect(SkRect::MakeLTRB(c.x() - h, c.y() - h, c.x() + h, c.y() + h));
      }
      if (surface.handles)
        for (const auto& vertex : surface.region) vertices.addCircle(device(vertex).x(), device(vertex).y(), float(kTrackingRegionRadius * device_scale));
    }
    stroke(canvas, grid.detach(), [&] { auto c = color; c.alpha = .55; return c; }(), palette, .8f, scale);
    stroke(canvas, region.detach(), [&] { auto c = color; c.alpha = .8; return c; }(), palette, 1.f, scale);
    stroke(canvas, exclusion.detach(), palette.tracking_lost, palette, 1.f, scale);
    stroke(canvas, edges.detach(), color, palette, surface.outline ? 1.f : (surface.selected ? 2.f : 1.5f), scale);
    SkPaint fill; fill.setAntiAlias(true);
    for (const auto& [path, filled] : {std::pair{handles.detach(), surface.handles}, std::pair{vertices.detach(), true}}) {
      if (path.isEmpty()) continue;
      fill.setStyle(SkPaint::kStroke_Style); fill.setStrokeWidth(float(2.5 * device_scale)); fill.setColor4f(sk_color(palette.tracking_backing));
      canvas.drawPath(path, fill);
      fill.setStyle(filled ? SkPaint::kFill_Style : SkPaint::kStroke_Style); fill.setStrokeWidth(float(1.2 * device_scale));
      fill.setColor4f(sk_color(color)); canvas.drawPath(path, fill);
    }
  }
  if (!overlay.picks.empty()) {
    // Surface Track picking: the corners so far, joined in pick order.
    SkPathBuilder line, dots;
    line.moveTo(device(overlay.picks.front()));
    for (std::size_t i = 1; i < overlay.picks.size(); ++i) line.lineTo(device(overlay.picks[i]));
    for (const auto& p : overlay.picks) dots.addCircle(device(p).x(), device(p).y(), float(3.5 * device_scale));
    stroke(canvas, line.detach(), palette.tracking_point, palette, 1.5f, scale);
    SkPaint fill; fill.setAntiAlias(true);
    const auto path = dots.detach();
    fill.setStyle(SkPaint::kStroke_Style); fill.setStrokeWidth(float(2.5 * device_scale)); fill.setColor4f(sk_color(palette.tracking_backing));
    canvas.drawPath(path, fill);
    fill.setStyle(SkPaint::kFill_Style); fill.setColor4f(sk_color(palette.tracking_point)); canvas.drawPath(path, fill);
  }
}
} // namespace vecto::renderer
