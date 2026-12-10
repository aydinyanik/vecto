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
// Curvature FX (texture-maps.md section 3): the mean curvature of the surface times
// Radius, encoded as gray over the input's coverage. Height input smooths Normal Map's
// height gradient (skia_height_gradient.hpp) by Radius; Normal input reads normal RGB.
// One gradient pass and one Gaussian (Field-varied Radius: a blend of up to eight exact
// Gaussians), then one derivative pass; GPU only, no readbacks.
[[nodiscard]] sk_sp<SkShader> curvature_fx_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, SceneDrawMetrics&);
}
}
