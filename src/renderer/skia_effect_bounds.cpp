#include "skia_effect_bounds.hpp"
#include "skia_effect_demand.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkMatrix.h"
#include <algorithm>
#include <cmath>

namespace vecto::renderer::detail {
core::Rect local_effect_bounds(const core::DrawItem& item, bool include_effects) noexcept {
  core::Rect bounds = item.path ? item.path->bounds : item.local_bounds;
  const auto add_stroke = [&](const core::EvaluatedAppearanceEntry& entry) {
    if (entry.perspective_stroke) { bounds = core::united(bounds, entry.perspective_stroke->output_bounds); return; }
    if(entry.brush_coverage) {bounds=core::united(bounds,entry.brush_coverage->bounds); return;}
    const double outward = core::stroke_outward_extent(entry);
    const auto source = item.path ? item.path->bounds : item.local_bounds;
    // Preserve horizontal/vertical source paths with a zero geometry extent.
    bounds = core::united(bounds, core::Rect{
        source.x - outward, source.y - outward,
        source.width + 2.0 * outward, source.height + 2.0 * outward});
  };
  for (const auto& layer : item.appearance_layers) {
    if (!layer.path) continue;
    const auto source = layer.path->bounds;
    const double outward = layer.kind == core::AppearanceEntryKind::stroke
        ? core::stroke_outward_extent(layer) : 0.0;
    bounds = core::united(bounds, core::transformed_bounds(core::Rect{
        source.x - outward, source.y - outward,
        source.width + 2.0 * outward, source.height + 2.0 * outward},
        layer.replay_transform));
  }
  for (const auto& entry : item.appearance_program)
    if (!entry.tag && entry.kind == core::AppearanceEntryKind::stroke) add_stroke(entry);
  for (const auto& style : item.style_program) {
    for (const auto& entry : style.entries)
      if (entry.kind == core::AppearanceEntryKind::stroke) add_stroke(entry);
    if (include_effects) bounds = core::effect_stack_visual_bounds(bounds, style.effects, {});
  }
  return bounds;
}

namespace {
thread_local int effect_source_depth{};
}  // namespace

EffectSourceScope::EffectSourceScope() noexcept { ++effect_source_depth; }
EffectSourceScope::~EffectSourceScope() { --effect_source_depth; }
bool drawing_effect_source() noexcept { return effect_source_depth > 0; }

core::Rect visible_effect_window(core::Rect bounds, const SkRect& visible, double side) noexcept {
  if (visible.isEmpty() || !visible.isFinite() || !(side > 0)) return bounds;
  // The visible part stays inside the window wherever the snapped center lands.
  const double larger = std::max(visible.width(), visible.height());
  side = std::max(side, larger / .75);
  // Both axes get the slack of the larger one. A square window around a wide view kept
  // several times the view's pixels above and below it (3.4 times for 2928 x 1694).
  const double slack = side - larger;
  const double width = visible.width() + slack;
  const double height = visible.height() + slack;
  const double step = side * .25;
  const double cx = std::round(visible.centerX() / step) * step, cy = std::round(visible.centerY() / step) * step;
  const double x0 = std::max(bounds.x, cx - width * .5), y0 = std::max(bounds.y, cy - height * .5);
  const double x1 = std::min(bounds.x + bounds.width, cx + width * .5);
  const double y1 = std::min(bounds.y + bounds.height, cy + height * .5);
  // Effect output entirely outside the window contributes nothing to this canvas.
  return x1 > x0 && y1 > y0 ? core::Rect{x0, y0, x1 - x0, y1 - y0} : core::Rect{};
}

SkRect canvas_local_bounds(const SkCanvas& canvas) noexcept {
  SkMatrix inverse;
  const auto size = canvas.getBaseLayerSize();
  if (size.isEmpty() || !canvas.getLocalToDeviceAs3x3().invert(&inverse)) return canvas.getLocalClipBounds();
  return inverse.mapRect(SkRect::Make(size));
}

namespace {
// `bounds` cut to `region`; empty when they do not meet.
core::Rect clipped(const core::Rect& bounds, double x, double y, double width, double height) noexcept {
  const double x0 = std::max(bounds.x, x), y0 = std::max(bounds.y, y);
  const double x1 = std::min(bounds.x + bounds.width, x + width);
  const double y1 = std::min(bounds.y + bounds.height, y + height);
  return x1 > x0 && y1 > y0 ? core::Rect{x0, y0, x1 - x0, y1 - y0} : core::Rect{};
}

// The raster rectangle on a canvas that is itself an effect raster. That raster is a fixed window
// already: the pan slack and the snapping of a view window only enlarged every raster inside an FX
// layer by another third per side, with a margin that changed with the snapped position.
core::Rect nested_effect_bounds(const core::DrawItem& item, const core::Rect& bounds, const SkRect& visible,
                                double texel, double window) {
  const auto covered = clipped(bounds, visible.x(), visible.y(), visible.width(), visible.height());
  if (covered.empty()) return covered;  // nothing of the effect reaches the parent raster
  if (const auto demand = effect_demand_bounds(item, covered, texel)) {
    const auto needed = clipped(bounds, demand->x, demand->y, demand->width, demand->height);
    if (!needed.empty()) return needed;
  }
  // A stage's sampling is not modeled: keep, on every side, the margin a view window has on average.
  const double larger = std::max(visible.width(), visible.height());
  const double margin = (std::max(window, larger / .75) - larger) * .5;
  return clipped(bounds, visible.x() - margin, visible.y() - margin,
                 visible.width() + 2 * margin, visible.height() + 2 * margin);
}
}  // namespace

core::Rect oversized_effect_bounds(const core::DrawItem& item, core::Rect bounds, const SkCanvas& canvas,
                                   double texel, double window, bool nested) {
  const auto visible = canvas_local_bounds(canvas);
  if (nested && !visible.isEmpty() && visible.isFinite()) {
    return nested_effect_bounds(item, bounds, visible, texel, window);
  }
  const auto view = visible_effect_window(bounds, visible, std::max(visible.width(), visible.height()) / .75);
  if (view.empty()) return view;
  if (const auto demand = effect_demand_bounds(item, view, texel)) {
    const auto needed = clipped(bounds, demand->x, demand->y, demand->width, demand->height);
    if (!needed.empty()) return needed;
  }
  return visible_effect_window(bounds, visible, window);
}
}  // namespace vecto::renderer::detail
