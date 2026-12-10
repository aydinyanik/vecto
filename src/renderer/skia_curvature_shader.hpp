#pragma once
#include "vecto/core/curvature_settings.hpp"
#include "vecto/core/document_primitives.hpp"
#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"

namespace vecto::core { class CurvatureAnalysis; }
namespace vecto::renderer::detail {
// Red = regular AO, green = inverted-normal AO. Rays originate at each pixel.
[[nodiscard]] sk_sp<SkShader> curvature_lobes_shader(const core::CurvatureAnalysis& analysis,
    const core::CurvatureSettings& settings, core::AffineTransform pixel_to_analysis, double band);
[[nodiscard]] sk_sp<SkShader> curvature_ramp_shader(sk_sp<SkShader> lobes, core::CurvatureRampMapping mapping);
}  // namespace vecto::renderer::detail
