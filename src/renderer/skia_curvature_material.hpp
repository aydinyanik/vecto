#pragma once
// Curvature Fill coordinate (docs/slices/CURV-001-curvature-proximity-field.md): the
// shared CurvatureAnalysis of the fill's Self silhouette or Source. GPU pixels trace
// normal-oriented visibility rays against a cached geometry BVH.
#include "vecto/core/evaluator.hpp"

#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"

#include <memory>
#include <vector>

namespace vecto::renderer::detail {

// A shader in owner-local coordinates whose red channel is the ramp coordinate
// (Influence or Signed); null when there is nothing to analyse.
[[nodiscard]] sk_sp<SkShader> curvature_coordinate_shader(
    const core::FillMaterialIntent& material, const core::DrawItem& item,
    const std::shared_ptr<const core::CanonicalPath>& self,
    const std::vector<core::EvaluatedSdfSource>& sources, core::EvaluationQuality quality, double device_scale);

}  // namespace vecto::renderer::detail
