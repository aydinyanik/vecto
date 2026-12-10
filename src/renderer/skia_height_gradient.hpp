#pragma once
#include "include/core/SkRefCnt.h"
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// The height gradient shared by Normal Map and Curvature (texture-maps.md section 3.2):
// Sobel derivatives of the Source Channel (core::NormalMapSource order) per stage pixel,
// in red (x, right) and green (y, down). Differentiation commutes with Gaussian
// smoothing, so the derivatives are smoothed instead of the heights: blurring the small
// derivatives avoids subtracting nearly equal, half-float smoothed heights.
[[nodiscard]] sk_sp<SkShader> height_gradient_shader(const sk_sp<SkImage>& input, int source);
// The gradient smoothed by a Gaussian of `sigma` stage pixels (none at zero) as signed
// F16 data, with no color-space conversion or clamping. GPU only, no readbacks.
[[nodiscard]] sk_sp<SkImage> smoothed_height_gradient(SkSurface& target, const sk_sp<SkImage>& input, int source,
    double sigma, SceneDrawMetrics&);
}  // namespace detail
}  // namespace vecto::renderer
