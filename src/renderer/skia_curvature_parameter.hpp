#pragma once
#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"
#include "vecto/core/document_primitives.hpp"
namespace vecto::core { struct EvaluatedCurvatureParameter; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> curvature_parameter_shader(const core::EvaluatedCurvatureParameter& parameter,
    core::Rect bounds, double scale, double multiplier);
}
