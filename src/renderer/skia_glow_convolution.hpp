#pragma once

#include "include/core/SkRefCnt.h"

class SkImage;
class SkShader;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
struct Rect;
}
namespace vecto::renderer { struct SceneDrawMetrics; }

namespace vecto::renderer::detail {
// Exponential Glow, Bloom and Halation light: every emitting pixel adds its own halo
// (a convolution), so overlapping halos sum smoothly instead of switching at the
// nearest edge. The kernel is a weighted sum of Gaussian blurs. Each emitting pixel
// owns its Radius, so a Radius Field reshapes the halo without masking it. Beside a
// straight edge, Exponential Glow decays as exp(-distance / Radius). `input` emits
// the light; Halation's highlight protection reads `original`.
[[nodiscard]] sk_sp<SkShader> distance_light_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input, const sk_sp<SkImage>& original,
    SceneDrawMetrics& metrics);
}  // namespace vecto::renderer::detail
