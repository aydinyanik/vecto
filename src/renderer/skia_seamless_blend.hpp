#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer {
struct SceneDrawMetrics;
namespace detail {
// Seamless Blend: a GPU multigrid Poisson solve that keeps the incoming
// artwork's gradients and pins its colors to `backdrop` (the captured artwork
// behind, in stage raster coordinates) just outside the coverage. Coverage is
// unchanged; a missing backdrop leaves the input as it is.
[[nodiscard]] sk_sp<SkShader> seamless_blend_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect bounds,
    double scale, core::EvaluationQuality, const sk_sp<SkImage>& input, const sk_sp<SkShader>& backdrop,
    SceneDrawMetrics&);
}
}
