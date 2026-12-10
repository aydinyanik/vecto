#pragma once
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/noise.hpp"

namespace vecto::renderer::detail {
inline core::AffineTransform effect_noise_mapping(const core::EvaluatedEffect& effect,
    core::ScalarNoiseMapping mapping, core::Rect bounds, core::Rect source,
    double scale, core::AffineTransform world) {
  const core::AffineTransform pixels{1 / scale, 0, 0, 1 / scale, bounds.x, bounds.y};
  if (mapping == core::ScalarNoiseMapping::object_bounds)
    return core::compose(core::scalar_noise_mapping_transform(mapping, source), pixels);
  if (effect.noise_object_mapping) {
    if (mapping == core::ScalarNoiseMapping::canvas) world = {};
    else return core::compose(core::scalar_noise_mapping_transform(mapping, {}),
        core::compose(*effect.noise_object_mapping, pixels));
  }
  return core::compose(core::scalar_noise_mapping_transform(mapping, source, world), pixels);
}
} // namespace vecto::renderer::detail
