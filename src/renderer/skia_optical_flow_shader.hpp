#pragma once
#include "include/core/SkRefCnt.h"
#include "vecto/core/evaluated_optical_flow.hpp"
class SkShader;
namespace vecto::core { struct EvaluatedOpticalFlowParameter; struct Rect; }
namespace vecto::renderer::detail {
[[nodiscard]] sk_sp<SkShader> optical_flow_grid_shader(const std::shared_ptr<const core::OpticalFlowGrid>&, core::OpticalFlowVectors);
// An FX parameter driven per pixel by an Optical Flow Field, in the FX raster's pixel
// space like effect_parameter: `bounds` is the owner-local rectangle of that space.
[[nodiscard]] sk_sp<SkShader> optical_flow_parameter_shader(const core::EvaluatedOpticalFlowParameter& parameter,
    core::Rect bounds, double scale, double multiplier);
}  // namespace vecto::renderer::detail
