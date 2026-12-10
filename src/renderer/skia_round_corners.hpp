#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkShader;
class SkImage;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Round Corners: rounds the convex and concave corners of the input's alpha
// silhouette with GPU distance floods (an opening for tips, a closing for
// valleys), optionally keeping parts thinner than the radius. GPU only.
[[nodiscard]] sk_sp<SkShader> round_corners_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
}
