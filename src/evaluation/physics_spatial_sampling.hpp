#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include <cmath>

namespace vecto::core {
inline SpatialMatrix sample_physics_spatial_transform(std::span<const PhysicsTransformInput> inputs, double frame) {
  SpatialMatrix result;
  for (const auto& input : inputs) {
    auto transform = input.base;
    for (const auto& track : input.tracks) if (const auto value = sample_track(track, frame)) {
      if (track.property == kSpatialEnabled) {
        if (const auto* enabled = std::get_if<bool>(&*value)) transform.spatial.enabled = *enabled;
        continue;
      }
      const auto* number = std::get_if<double>(&*value);
      if (!number || !std::isfinite(*number)) continue; // compiled, typed document tracks
      if (const auto* spec = spatial_number(track.property)) transform.spatial.*spec->member = *number;
      else {
        if (track.property == kTransformPositionX) transform.position.x = *number;
        if (track.property == kTransformPositionY) transform.position.y = *number;
        if (track.property == kTransformRotation) transform.rotation = *number;
        if (track.property == kTransformScaleX) transform.scale.x = *number;
        if (track.property == kTransformScaleY) transform.scale.y = *number;
        if (track.property == kTransformOriginX) transform.origin.x = *number;
        if (track.property == kTransformOriginY) transform.origin.y = *number;
        transform.affine.reset();
      }
    }
    result = compose(result, spatial_matrix(transform));
  }
  return result;
}
} // namespace vecto::core
