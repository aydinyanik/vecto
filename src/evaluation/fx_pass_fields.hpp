#pragma once

#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/eval_context.hpp"

#include <functional>
#include <span>
#include <vector>

namespace vecto::core {
struct EffectFieldTarget;
struct FieldAssignment;
struct FieldStackSampler;

// Per-pass Field maps for an effect inside repeating FX Groups whose Field stack reads
// Repeat Iteration (Index Field, Counts: Repeat Iteration). The nearest repeating group
// counts the passes. Separable stacks become an EvaluatedFieldPassProgram: spatial
// sources rasterized once, per-pass iteration values, evaluated per texel on the GPU.
// Other stacks, and FX that read map pixels on the CPU, raster one exact map per pass
// through `prepare_pass`. Writes the maps into the effect's pass slots; the effect's
// ordinary maps (already sampled for `bounds`) stay the reference for each target.
void bind_fx_pass_fields(std::vector<EvaluatedEffect>& effects, EvaluatedEffect& effect,
    const FieldStackSampler& sampler, std::span<const EffectFieldTarget> targets,
    std::span<const FieldAssignment> layers, Rect bounds, EvaluationQuality quality,
    const std::function<FieldStackSampler(RepeatIteration)>& prepare_pass);

// An ordinary FX parameter whose Field stack has Noise, Linear, Radial, Ellipse, Rectangle
// or Path curve data sources (the last only with `path_sources`: its renderer must prepare
// them, skia_path_field_parameter.hpp), as a one-pass EvaluatedFieldPassProgram evaluated per output pixel
// on the GPU; other spatial sources become raster operands. False when the stack keeps
// the CPU map: history, Color Values, no procedural source or an unsupported layer.
[[nodiscard]] bool sample_field_program_map(const FieldStackSampler& sampler, const EffectFieldTarget& target,
    EvaluatedEffect::ParameterMap& map, Rect bounds, EvaluationQuality quality,
    bool include_single_shape = false, bool path_sources = true);
} // namespace vecto::core
