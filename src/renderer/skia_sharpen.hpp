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
// Fused High Pass -> hard Threshold for an already encoded, opaque scalar mask.
// Reuses High Pass's alpha-normalized Gaussian neighborhood without repeated
// color encoding/decoding or an intermediate High Pass image.
[[nodiscard]] sk_sp<SkShader> high_pass_threshold_shader(SkSurface&,
    const sk_sp<SkImage>& mask, double radius, double threshold, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> high_pass_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
[[nodiscard]] sk_sp<SkShader> sharpen_shader(SkSurface&, const core::EvaluatedEffect&,
    core::Rect bounds, double scale, core::EvaluationQuality, const sk_sp<SkImage>&, SceneDrawMetrics&);
}
}
