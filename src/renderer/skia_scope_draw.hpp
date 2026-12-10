#pragma once
#include "vecto/core/evaluator.hpp"
#include <functional>
class SkCanvas;
namespace vecto::renderer {
struct SceneDrawMetrics;
struct SceneDrawOverrides;
using ScopeInputDraw = std::function<void(SkCanvas&)>;
using ScopeItemDraw = std::function<void(SkCanvas&, const core::DrawItem&, core::AffineTransform)>;
// Draws the scene items [begin, end) of the scope being drawn, including nested scopes.
using ScopeRangeDraw = std::function<void(SkCanvas&, std::size_t, std::size_t)>;
// All arguments are borrowed for this synchronous draw, including callbacks.
void draw_paint_scope(SkCanvas&, const core::EvaluatedScene&, std::size_t,
    SceneDrawMetrics&, const SceneDrawOverrides*, const ScopeInputDraw&,
    const ScopeRangeDraw& draw_range = {});
void apply_paint_scope_clip(SkCanvas&,const core::EvaluatedPaintScope&,SceneDrawMetrics&);
void draw_ordered_scopes(SkCanvas&, const core::EvaluatedScene&, const core::EvaluatedArtboard&,
    core::AffineTransform, const core::CanvasProjection&, double, SceneDrawMetrics&,
    const SceneDrawOverrides*, bool, const ScopeItemDraw&);
}
