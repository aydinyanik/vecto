#pragma once

// GAME-021: secondary-motion math shared by Vecto's Spring and Spring Chain history and the
// game runtime's stateful constraints (docs/plans/game-character-runtime.md, GAME-021). Both
// integrate with these same substep functions; only the stepping around them differs: Vecto
// steps whole frames from the playback start, the runtime steps a fixed rate forward.
// Plain values only: no allocation, no exceptions.

#include "vecto_runtime_rig/rig_math.hpp"

#include <span>

namespace vecto_runtime::rig {

// Substeps are at most 1/240 s, and short enough that omega * substep <= 0.25.
inline constexpr double kSecondaryRate = 240;
inline constexpr double kSecondaryStability = 0.25;

// Vecto's substep count for `seconds` of motion with angular frequency `omega` (rad/s):
// at least 1, at most 4096.
[[nodiscard]] double secondary_substeps(double seconds, double omega) noexcept;
// The game runtime's fixed step rate (steps per second) for `omega`: 240 times the smallest
// whole number that keeps omega / rate <= 0.25. A frame of 1/fps seconds gives Vecto the same
// step when its substep count times fps equals this rate.
[[nodiscard]] double secondary_step_rate(double omega) noexcept;

// --- Spring: five channels (position x, y, rotation in unwrapped degrees, scale x, y) ---

struct SpringSettings final {
  double omega{};         // 2 pi frequency
  double damping{};       // ratio, 1 = critical
  double max_distance{};  // > 0 clips the position deviation
  double max_angle{};     // > 0 clips the rotation deviation (degrees)
  Channels mask;          // springy channels; the others follow the target
};

// One substep of `h` seconds toward `target` moving with `target_velocity`: a damped
// oscillator per masked channel whose dashpot acts on the velocity relative to the target;
// the limits clip the deviation and its outward relative velocity.
void spring_substep(double position[5], double velocity[5], const double target[5], const double target_velocity[5],
                    const SpringSettings& settings, double h) noexcept;

// --- Spring Chain: point masses at the joints of a Bone chain --------------------------

// One segment's settings, blended from the Root and Tip values along the chain.
struct ChainSegment final {
  double omega{};
  double zeta{};
  double gravity{};
  double limit{};  // Max Angle, radians; 0 = none
};

struct ChainSettings final {
  double frequency_root{};
  double frequency_tip{};
  double damping_root{};
  double damping_tip{};
  double gravity_root{};
  double gravity_tip{};
  double max_angle_root{};  // degrees
  double max_angle_tip{};
  double drag{};
  double stretch{};
};

// Fills `segments` (one per Bone, root first) and returns the fastest omega.
double chain_segments(const ChainSettings& settings, std::span<ChainSegment> segments) noexcept;

// One substep of `h` seconds. `joints`, `velocities` (n + 1 each) are the state, `start` is
// scratch of the same size, `targets` the animated joints at the substep's time, `low` and
// `high` per segment the bend range a Bone limit allows (radians), `down` the gravity vector
// of 1 unit/s² in the simulation space.
void spring_chain_substep(std::span<Vec2> joints, std::span<Vec2> velocities, std::span<Vec2> start,
                          std::span<const Vec2> targets, std::span<const ChainSegment> segments,
                          std::span<const double> low, std::span<const double> high, Vec2 down,
                          const ChainSettings& settings, double h) noexcept;

// One segment's result: the simulated minus the animated angle (degrees) and the simulated
// length factor.
void spring_chain_offset(Vec2 joint, Vec2 next_joint, Vec2 target, Vec2 next_target, double& rotation,
                         double& stretch) noexcept;

}  // namespace vecto_runtime::rig
