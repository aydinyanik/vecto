#pragma once

// GAME-020: per-instance state of the constraint program (chunk CNST) and the targets the
// game sets. The program runs inside Instance::pose() after forward kinematics and before
// the region quads (runtime/spec/format.md, section "Constraints").

#include "vecto_runtime_rig/rig_math.hpp"

#include <cstdint>
#include <vector>

namespace vecto_runtime {

class Character;
class Instance;
class Pose;
class ConstraintRunner;

// Runs the character's constraint program on `instance` after forward kinematics and puts
// the changed world frames into `out` (called by Instance::pose()).
void run_constraints(Instance& instance, Pose& out) noexcept;

// A position (character space) and optionally a world rotation (degrees) the game gives a
// node, usually an IK target or an external target. It replaces where the action put it.
struct TargetOverride {
  bool position = false;
  bool rotation = false;
  double x = 0;
  double y = 0;
  double degrees = 0;
};

// Storage of one Instance. prepare() allocates everything once; posing reuses it.
class ConstraintState final {
 public:
  void prepare(const Character& character);
  // Every entry's Strength back to its stored value (before the action's tracks).
  void reset(const Character& character) noexcept;

  std::vector<double> strength;           // per entry
  std::vector<TargetOverride> overrides;  // per node
  bool any_override = false;

  // Scratch of one pose.
  std::vector<rig::Frame> mapping;  // per node: constraint frame between parent and channels
  std::vector<std::uint8_t> dirty;  // per node
  std::vector<std::uint32_t> chain;
  std::vector<double> manual_stretch;
  std::vector<rig::Frame> frames;
  std::vector<rig::Vec2> joints;
  std::vector<double> lengths;
  std::vector<double> rest_turn;
  std::vector<double> sign;
  std::vector<double> scale;
  std::vector<double> direct;
  std::vector<rig::BoneLimit> limits;
  std::vector<rig::Candidate> candidates;
};

}  // namespace vecto_runtime
