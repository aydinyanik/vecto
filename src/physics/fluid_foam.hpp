#pragma once
#include "vecto/core/physics_fluid.hpp"

#include <vector>

namespace vecto::physics::flip {
// Advances the display-only particle state after a committed substep: age, the
// time-smoothed display velocity, and whitewater foam. Foam forms where liquid moves faster than `foam_speed` (most
// strongly near the free surface) or shears against its neighbours, and decays
// exponentially over `foam_lifetime`. It never feeds back into the motion.
// Granular material only ages. Nothing runs unless Data Gradient Data is recorded.
void advance_foam(const core::PhysicsFluidSettings&, std::vector<core::PhysicsFluidParticle>&, double dt);
} // namespace vecto::physics::flip
