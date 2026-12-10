#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/geometry_evaluation_context.hpp"
class SkSurface;
class SkImage;
class SkShader;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
[[nodiscard]] sk_sp<SkShader> shadows_highlights_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
}
