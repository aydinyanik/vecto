#pragma once
#include "include/core/SkRefCnt.h"
#include <cstdint>
class SkImage;
class SkShader;
class SkSurface;
namespace vecto::core { struct EdgeSmoothingSettings; enum class EvaluationQuality : std::uint8_t; }
namespace vecto::renderer { struct SceneDrawMetrics;
namespace detail {
// Tensor-guided diffusion of premultiplied working colors. pixel_scale converts
// source pixels to the bounded effect raster; analysis never modifies source intent.
[[nodiscard]] sk_sp<SkShader> coherence_diffusion_shader(SkSurface&, const core::EdgeSmoothingSettings&,
    core::EvaluationQuality, const sk_sp<SkImage>&, double pixel_scale, SceneDrawMetrics&);
}}
