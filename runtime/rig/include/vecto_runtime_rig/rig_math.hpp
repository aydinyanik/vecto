#pragma once

// Rig and constraint math shared by Vecto's constraint pass and the game runtime
// (docs/plans/game-character-runtime.md section 4.5). Vecto's evaluator and the runtime's
// constraint program call these same functions, so both compute the same numbers from the
// same inputs. Plain values only: no Vecto document types, no allocation, no exceptions.
//
// Spaces: every point and frame is in the caller's stated space (a chain's root parent
// space, or world). Angles are degrees unless a name says radians; a positive angle turns
// +X toward +Y.

#include <cstddef>
#include <optional>
#include <span>

namespace vecto_runtime::rig {

struct Vec2 final {
  double x{};
  double y{};
};

// 2D affine map: x' = a * x + c * y + tx, y' = b * x + d * y + ty.
struct Frame final {
  double a{1};
  double b{};
  double c{};
  double d{1};
  double tx{};
  double ty{};
};

// --- Frames -------------------------------------------------------------------------

[[nodiscard]] Frame compose(const Frame& parent, const Frame& local) noexcept;
// None when the determinant is not finite or at most 1e-12 in magnitude.
[[nodiscard]] std::optional<Frame> inverse(const Frame& value) noexcept;
[[nodiscard]] Vec2 transform_point(const Frame& value, Vec2 point) noexcept;
// Rotation by `radians` about `pivot`.
[[nodiscard]] Frame rotation_about(Vec2 pivot, double radians) noexcept;
// Whether `m` has a uniform scale without shear; `mirror` is -1 for a negative determinant.
[[nodiscard]] bool similarity(const Frame& m, double& mirror) noexcept;
// `radians` wrapped into [-pi, pi].
[[nodiscard]] double wrap_radians(double radians) noexcept;

// --- Bones --------------------------------------------------------------------------

// A Bone's rotation limit: `minimum` and `maximum` are degrees relative to `rest`, the
// captured rest rotation in the same winding as the rotation channel.
struct BoneLimit final {
  bool enabled{};
  double minimum{-180};
  double maximum{180};
  double rest{};
};

// A rotation channel value (degrees) clamped to the limit around its rest angle, wrapped
// about the middle of the allowed range.
[[nodiscard]] double limited_rotation(const BoneLimit& limit, double degrees) noexcept;

// --- IK Chain -----------------------------------------------------------------------

struct IkSettings final {
  double soft_reach{};            // share of the chain's reach eased before full reach
  double max_stretch{1.5};        // largest length factor with stretch on
  double stretch_distribution{};  // -1 root only, 0 even, 1 end only
  double min_compression{1};      // smallest squash factor with stretch on
  bool stretch{};
};

struct Reach final {
  double reach;
  double lambda;
};

// Soft reach eases the last part of the reach continuously; stretch then scales the chain
// so its tip reaches the target up to Max Stretch. `total` is the chain's longest reach.
[[nodiscard]] Reach soft_reach(const IkSettings& ik, double d, double total) noexcept;

// Two Bones of lengths `a` and `b` share the extra length of factor `lambda`.
void two_bone_stretch(const IkSettings& ik, double a, double b, double lambda, double& lambda_root,
                      double& lambda_end) noexcept;
// The bend side of a two-bone chain without a Bend Target: the rest bend, else the end
// Bone's channel bend, else +1 (before Flip Bend).
[[nodiscard]] double two_bone_rest_side(double end_rest, double end_channel, double mirror) noexcept;
// The bend side toward a Bend Target at `to_bend` from the chain root, `to_target` being
// the root-to-target vector; `side` when they are collinear.
[[nodiscard]] double bend_target_side(Vec2 to_target, Vec2 to_bend, double side) noexcept;
// Squash past the end Bone's limit: with stretch on, a target closer than the limited bend
// can reach compresses both Bones by the returned factor (none when nothing changes).
// `p0`, `elbow0` and `tip0` are the Direct pose's root, elbow and tip; `end_channel` the
// end Bone's channel rotation; `sign` the orientation of the end Bone's channel space.
[[nodiscard]] std::optional<double> two_bone_squash(const IkSettings& ik, const BoneLimit& end_limit, Vec2 p0,
                                                    Vec2 elbow0, Vec2 tip0, double end_channel, double sign,
                                                    double side, double reach, double la, double lb) noexcept;
// The angle (radians) of the root segment that places the tip `reach` from the root along
// `gamma`, bending toward `side`.
[[nodiscard]] double two_bone_root_angle(double la, double lb, double reach, double gamma, double side) noexcept;

// Three or more Bones bend evenly: every joint adds the same bend `theta` on top of its rest
// angle, limits clamp each joint, and a 1-D search on `theta` meets the reach.
struct EvenBendChain final {
  std::span<const double> lengths;    // each Bone's segment length at the Direct pose
  std::span<const double> rest_turn;  // each joint's turn at the rest angle (radians; [0] unused)
  std::span<const double> sign;       // orientation of each Bone's channel space
  std::span<const BoneLimit> limits;  // each Bone's limit (and rest rotation)
  std::span<double> scale;            // in: 1 per Bone; out: each Bone's length factor
};
struct EvenBend final {
  double theta;  // the bend, radians
  double reach;  // the reach after soft reach and stretch
  Vec2 tip;      // root-to-tip vector of the solved shape with the root Bone along +X
};
// `side` is the bend side (joints turn against it); `d` the root-to-target distance.
[[nodiscard]] EvenBend even_bend(const IkSettings& ik, const EvenBendChain& chain, double side, double d) noexcept;
// Joint `limit`'s channel rotation at bend `theta`.
[[nodiscard]] double even_bend_channel(const BoneLimit& limit, double sign, double side, double theta) noexcept;

// End follow: a child Bone of the end Bone turns toward `goal` (world degrees) by `share`.
// `base` is its channel rotation, `local_angle` and `world_angle` its current angles in its
// parent's space and in world, `sign` its parent space's orientation.
struct FollowTurn final {
  double current;  // the current rotation in the channel's winding
  double turned;   // the rotation after the follow, within the limit
};
[[nodiscard]] FollowTurn follow_rotation(const BoneLimit& limit, double base, double local_angle, double world_angle,
                                         double goal, double sign, double share) noexcept;

// --- Constraint tags ----------------------------------------------------------------

// A matrix's channels about a pivot (the shear is not a channel).
struct Pose final {
  Vec2 position{};
  double rotation{};  // degrees
  Vec2 scale{1, 1};
};

struct Channels final {
  bool position_x{true};
  bool position_y{true};
  bool rotation{true};
  bool scale_x{true};
  bool scale_y{true};
};

enum class Axis { x_positive, x_negative, y_positive, y_negative };

// The owner rotation that turns `axis` from `from` toward `to`; none when they coincide.
// A mirrored owner (negative determinant) has its Y axis on the other side.
[[nodiscard]] std::optional<double> aim_rotation(Vec2 from, Vec2 to, Axis axis, bool mirrored) noexcept;
// The owner rotation that lays `axis` along a tangent angle.
[[nodiscard]] double axis_rotation(double tangent_degrees, Axis axis, bool mirrored) noexcept;

// Distance: the owner moved along the line from the target to the kept distance
// (`keep`), or into [minimum, maximum]; none when they coincide.
[[nodiscard]] std::optional<Vec2> distance_position(Vec2 owner, Vec2 target, bool keep, double distance,
                                                    double minimum, double maximum) noexcept;

// Limit ranges, per channel, in the tag's space. Rotation in degrees, scale as factors.
struct LimitRanges final {
  double position_x_min, position_x_max, position_y_min, position_y_max;
  double rotation_min, rotation_max;
  double scale_x_min, scale_x_max, scale_y_min, scale_y_max;
};
// Clamps the channels `mask` selects. `reference` unwraps the rotation (the owner's
// authored winding), so limits beyond ±180° hold.
[[nodiscard]] Pose limit_pose(const Pose& from, const Channels& mask, const LimitRanges& ranges,
                              double reference) noexcept;

[[nodiscard]] double mix(double a, double b, double t) noexcept;
// Scale blends multiplicatively when both ends share a sign, else linearly (a flip).
[[nodiscard]] double mix_scale(double a, double b, double t) noexcept;

struct Candidate final {
  Pose channels;
  double weight{};
};
// Weighted mean of the targets' channels: rotation unwrapped around the first candidate,
// scale in log space per sign. `candidates` must not be empty.
[[nodiscard]] Pose blend(std::span<const Candidate> candidates) noexcept;
// The owner's channels after Strength `t`: the masked channels move from `from` toward
// `constrained`; rotation along the shortest arc, or by whole turns (`history`, Spring and
// Delay).
[[nodiscard]] Pose apply_strength(const Pose& from, const Pose& constrained, const Channels& mask, double t,
                                  bool history) noexcept;

}  // namespace vecto_runtime::rig
