#pragma once
#include "vecto/core/evaluator.hpp"
#include "include/core/SkRefCnt.h"
#include <memory>
class SkCanvas;
class SkShader;
namespace vecto::renderer {
struct SceneDrawMetrics;
// Draws a Pattern's repeated output. The destination's local space is world space.
void draw_pattern_scope(SkCanvas& destination, const std::shared_ptr<const core::EvaluatedPatternTile>& tile,
                        SceneDrawMetrics& metrics);
// Pattern Fill paint for an item drawn in its local space; null when unbound.
[[nodiscard]] sk_sp<SkShader> pattern_material_shader(SkCanvas& canvas,
    const std::shared_ptr<const core::EvaluatedPatternTile>& tile, const core::FillMaterialIntent& material,
    const core::AffineTransform& item_world, SceneDrawMetrics& metrics);
}  // namespace vecto::renderer
