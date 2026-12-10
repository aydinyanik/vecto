#pragma once
// Rig mirroring (docs/features/painting-and-animation.md section 11, Stage 11a).
// A mirror reflects across a world-vertical line. In an object's parent space that is
// a reflection R(c, α): across the line through `c` at angle α. Bones and other
// frames stay proper rotations (their contents reflect across their own X axis, so
// children mirror with R(0, 0)); leaf artwork reflects with a negative Y scale.
// Left/right names swap; geometry never depends on names.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_primitives.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct TransformIntent;

struct RigReflection final {
  Point centre{};
  double angle{};  // degrees: the mirror line's direction
  friend bool operator==(const RigReflection&, const RigReflection&) = default;
};
// Children of a mirrored frame: across their parent's X axis.
inline constexpr RigReflection kRigChildReflection{{0, 0}, 0};

[[nodiscard]] Point reflect_point(const RigReflection&, Point) noexcept;
[[nodiscard]] Point reflect_vector(const RigReflection&, Point) noexcept;
// The world-vertical line through `world_centre`, in the space of `parent_world`.
[[nodiscard]] std::optional<RigReflection> parent_reflection(const AffineTransform& parent_world, Point world_centre);

// Swaps whole-word side tokens: L/R, Left/Right (any case), separated by spaces,
// underscores, dots or hyphens ("Arm L", "hand_r", "Left Eye"). Unchanged without one.
[[nodiscard]] std::string mirrored_side_name(std::string_view name);
[[nodiscard]] bool has_side_name(std::string_view name);

// Whether a node mirrors as a frame (a Group: Bones, Nulls, layers; contents follow)
// or as leaf artwork (flipped by a negative Y scale).
[[nodiscard]] bool rig_mirror_frame(const Document&, const Uuid&);
// Mirrors a node's transform in its parent space.
void mirror_transform(TransformIntent&, const RigReflection&, bool frame);
// A keyed or posed transform channel's mirrored value (`other` is the paired position
// channel at the same time, for reflections that mix X and Y).
[[nodiscard]] double mirror_transform_channel(std::string_view property, double value, double other,
                                              const RigReflection&, bool frame);
// Whether a transform channel's values change under a mirror (rotation, positions,
// and the flipped Y scale or origin).
[[nodiscard]] bool rig_mirrored_channel(std::string_view property) noexcept;
// A key of a mirrored transform channel: its value (mirror_transform_channel) and
// tangents, whose slopes follow a negated channel and reset under a reflection that
// mixes X and Y.
void mirror_transform_key(AnimationKey&, std::string_view property, double other, const RigReflection&, bool frame);
// Whether a Bone or constraint tag setting's values change under a mirror: Bone limits
// negate (their min and max addresses swap), IK End Offsets negate, and Spring Chain
// gravity turns to 180 degrees minus its angle.
[[nodiscard]] bool rig_mirrored_setting(std::string_view property) noexcept;
// A key of a mirrored setting track: its value and its tangent slopes and exact control
// offsets, which follow the negated value.
void mirror_setting_key(AnimationKey&, std::string_view property);
// A pose's change from Neutral of one channel, mirrored (rotation and the reflected
// position component turn; scale factors and other values are unchanged). `other` is
// the paired position delta.
[[nodiscard]] AnimationValue mirror_pose_delta(std::string_view property, const AnimationValue& delta,
                                               const AnimationValue& other, const RigReflection&);

}  // namespace vecto::core
