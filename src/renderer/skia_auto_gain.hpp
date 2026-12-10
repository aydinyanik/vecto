#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/geometry_evaluation_context.hpp"
class SkSurface;
class SkImage;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer { struct SceneDrawMetrics; class HistogramProbe; }
namespace vecto::renderer::detail {
[[nodiscard]] bool draw_auto_gain_stage(SkSurface&, const core::EvaluatedEffect&,
    const sk_sp<SkImage>& input, core::Rect bounds, double scale, core::EvaluationQuality,
    SceneDrawMetrics&, HistogramProbe* histogram = nullptr);
}
