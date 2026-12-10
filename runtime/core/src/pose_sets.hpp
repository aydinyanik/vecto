#pragma once

// GAME-022: the pose-set blend (pose_sets.cpp), called by run_controls (controls.cpp).

namespace vecto_runtime {

class Instance;

// Blends every pose set, in stored order, into the instance's local node values and slot
// visibility, with the poses' effective weights in ControlState::effective.
void blend_pose_sets(Instance& instance) noexcept;

}  // namespace vecto_runtime
