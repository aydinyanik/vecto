#pragma once
// Spring Chain dynamics (docs/features/painting-and-animation.md section 10, Stage 9):
// point masses at the joints of a Bone chain, pulled toward the animated chain carried
// by each simulated parent segment (Frequency, Damping Ratio), with Gravity and Drag.
// The root joint follows the animation; lengths are projected root to tip (Stretch
// lets them give) and each joint's bend stays within Max Angle and its Bone's rotation
// limit, so a held limit stores no hidden energy. Velocities come from the projected
// positions. The result is each segment's turn and length factor, which the frame pass
// applies to the Bones.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/object_constraint.hpp"

#include <span>
#include <vector>

namespace vecto::core {
class Document;

// A Spring Chain's animated pose at one time, in its simulation space (the artboard, or
// the root Bone's parent in Parent space): the joints from the root pivot to the end
// Bone's tip; per segment, the bend change its Bone's rotation limit allows around the
// animated bend (radians; unbounded without a limit); and the simulation-space vector
// of 1 px/s² of gravity toward the Gravity Angle.
struct SpringChainPose final {
  std::vector<Point> joints;
  std::vector<double> low, high;
  Point down{0, 1};
};

struct SpringChainState final {
  std::vector<Point> joints, velocities;  // velocities[0]: the root joint's
  std::vector<Point> targets;  // the animated joints at the state's time
  bool rested{};               // false until a valid pose started the chain at rest
};

// The animated pose of the chain `bones` (root first) of `sampled`, as its frame pass
// left it; no joints when a Bone has no world or the simulation space is singular.
[[nodiscard]] SpringChainPose spring_chain_pose(const Document& sampled, std::span<const Uuid> bones,
                                                const ConstraintTag&);
// Starts the chain at rest on `pose`.
void rest_spring_chain(SpringChainState&, const SpringChainPose&);
// Advances over `seconds` toward `to`, the animated joints moving linearly from the
// state's targets, on substeps of at most 1/240 s. A pose with a different joint count
// restarts the chain at rest.
void advance_spring_chain(SpringChainState&, const SpringChainPose& to, const ConstraintTagSettings&, double seconds);
// Per segment, root first: the simulated minus the animated angle (degrees, in the
// simulation space) and the simulated length factor.
void spring_chain_offsets(const SpringChainState&, std::vector<double>& rotations, std::vector<double>& stretches);
}  // namespace vecto::core
