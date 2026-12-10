#pragma once

#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkRefCnt.h"

class SkShader;

namespace vecto::renderer::detail {
// One pass of an FX parameter's Field stack program (core::EvaluatedFieldPassProgram):
// a stack reading Repeat Iteration, or an ordinary stack with procedural sources. The
// layer program is compiled to SkSL once per stack shape; layer settings, procedural
// placements and the pass's iteration values are uniforms, so editing values or
// Iterations never recompiles. Without procedural sources each map texel is evaluated
// from the shared operand rasters and filtered like an ordinary parameter map (bilinear,
// clamped); with them every output pixel is evaluated, interpolating the rasters.
// Returns the parameter in FX raster coordinates, multiplied by `multiplier`.
[[nodiscard]] sk_sp<SkShader> field_pass_parameter_shader(const core::EvaluatedEffect::ParameterMap& map,
    core::Rect bounds, double scale, double multiplier, double offset = 0);
} // namespace vecto::renderer::detail
