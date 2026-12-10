#pragma once
#include "vecto/core/field_layers.hpp"
#include "vecto/core/profile_animation.hpp"

namespace vecto::core {
inline void sample_physics_field_layer(PhysicsForceField& field, double frame) {
  for (const auto& track : field.layer_tracks)
    if (const auto value = sample_track(track, frame))
      set_field_layer_property(field.assignment, track.property, *value);
  bound_sampled_profile(field.assignment.remap, 0, 1, false, -1);
}
} // namespace vecto::core
