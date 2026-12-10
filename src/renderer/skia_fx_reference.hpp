#pragma once
#include "vecto/core/document_value_types.hpp"
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; }
namespace vecto::renderer { struct SceneDrawMetrics; }
namespace vecto::renderer::detail {
bool draw_fx_reference(SkSurface&, const core::EvaluatedEffect&, core::AffineTransform world,
                       core::Rect bounds, double scale, SceneDrawMetrics&);
}
