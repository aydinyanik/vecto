#pragma once

// GAME-020: binary layout of the constraint program, chunk CNST (runtime/spec/format.md,
// section "Constraints"). Records are read in place like the other chunks.

#include "vecto_runtime/format.hpp"

#include <cstdint>
#include <string_view>

namespace vecto_runtime {

namespace tag {
inline constexpr std::uint32_t cnst = make_tag('C', 'N', 'S', 'T');
}  // namespace tag

// Program entries in evaluation order.
enum class ConstraintKind : std::uint32_t {
  bone_limit = 0,
  parent = 1,
  transform = 2,
  ik_chain = 3,
  aim = 4,
  limit = 5,
  distance = 6,
  // GAME-021: the stateful kinds (constraint_stateful.hpp); 7 to 15 are left to other kinds.
  spring = 16,
  delay = 17,
  spring_chain = 18,
};
inline constexpr std::uint32_t kConstraintKindCount = 7;
// GAME-021: one past the largest kind number in use; the JSON form looks names up below it.
inline constexpr std::uint32_t kConstraintKindNameLimit = 19;

// ConstraintRecord::flags.
inline constexpr std::uint32_t kConstraintLocal = 1u << 0;  // parent space (Transform, Limit)
inline constexpr std::uint32_t kConstraintPositionX = 1u << 1;
inline constexpr std::uint32_t kConstraintPositionY = 1u << 2;
inline constexpr std::uint32_t kConstraintRotation = 1u << 3;
inline constexpr std::uint32_t kConstraintScaleX = 1u << 4;
inline constexpr std::uint32_t kConstraintScaleY = 1u << 5;
inline constexpr std::uint32_t kConstraintStretch = 1u << 6;        // IK Chain
inline constexpr std::uint32_t kConstraintFlipBend = 1u << 7;       // IK Chain
inline constexpr std::uint32_t kConstraintDistanceLimit = 1u << 8;  // Distance: limit, else keep
inline constexpr std::uint32_t kConstraintFlagMask = (1u << 9) - 1;

// ConstraintRecord::params by kind.
namespace constraint_param {
inline constexpr std::uint32_t soft_reach = 0;  // IK Chain
inline constexpr std::uint32_t max_stretch = 1;
inline constexpr std::uint32_t stretch_distribution = 2;
inline constexpr std::uint32_t min_compression = 3;
inline constexpr std::uint32_t end_follow = 4;
inline constexpr std::uint32_t end_offset = 5;
inline constexpr std::uint32_t position_x_min = 0;  // Limit, 0 to 9 in this order
inline constexpr std::uint32_t distance = 0;        // Distance
inline constexpr std::uint32_t distance_min = 1;
inline constexpr std::uint32_t distance_max = 2;
}  // namespace constraint_param
inline constexpr std::uint32_t kConstraintParamCount = 12;

// Tracks of a constraint (TrackRecord::target_kind) and their one channel.
inline constexpr std::uint32_t kConstraintTargetKind = 2;
inline constexpr std::uint32_t kConstraintChannelStrength = 32;

struct ConstraintRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t kind;  // ConstraintKind
  std::uint32_t owner;  // ref node
  std::uint32_t flags;  // kConstraint*
  float strength;
  std::uint32_t first_target;
  std::uint32_t target_count;
  std::uint32_t end_bone;     // ref node (IK Chain)
  std::uint32_t end_target;   // ref node (IK Chain)
  std::uint32_t bend_target;  // ref node or none (IK Chain)
  std::uint32_t axis;         // Aim: 0 +X, 1 -X, 2 +Y, 3 -Y
  float params[kConstraintParamCount];
};

struct ConstraintTargetRecord {
  std::uint32_t node;  // ref node
  float weight;
  float offset_x;
  float offset_y;
  float offset_rotation;
  float offset_scale_x;
  float offset_scale_y;
};

static_assert(sizeof(ConstraintRecord) == 96);
static_assert(sizeof(ConstraintTargetRecord) == 28);

// Text names used by the JSON form; empty for an unknown value.
std::string_view constraint_kind_name(ConstraintKind kind) noexcept;
std::string_view constraint_axis_name(std::uint32_t axis) noexcept;

}  // namespace vecto_runtime
