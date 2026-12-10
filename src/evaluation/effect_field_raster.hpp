#pragma once

#include "vecto/core/evaluated_effect.hpp"

#include <span>

namespace vecto::core {
struct EffectFieldTarget;
struct FieldAssignment;
struct FieldStackSampler;

// Targets and maps have matching order. All positions are FX owner-local.
void sample_effect_field_maps(const FieldStackSampler& sampler,
    std::span<const EffectFieldTarget> targets, std::span<const FieldAssignment> layers,
    std::span<EvaluatedEffect::ParameterMap> maps, Rect bounds, EvaluationQuality quality,
    bool allow_color_range_gpu = false, bool allow_object_field_gpu = false, unsigned maximum_dimension = 0);
} // namespace vecto::core
