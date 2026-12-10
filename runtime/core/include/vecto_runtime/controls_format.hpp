#pragma once

// GAME-022: binary layout of controls, pose sets and path attachments, chunk CTRL
// (runtime/spec/format.md, section "Controls, poses and paths"), and the numbers this slice
// adds to other chunks: the Path Follow constraint kind, its progress channel, and the
// control and pose track kinds. Records are read in place like the other chunks.

#include "vecto_runtime/format.hpp"

#include <cstdint>

namespace vecto_runtime {

namespace tag {
inline constexpr std::uint32_t ctrl = make_tag('C', 'T', 'R', 'L');
}  // namespace tag

// A CNST entry that places its owner on a path attachment (section "Constraints"). Its
// params: progress (0), align (1: 0 or 1), follow_stretch (2: 0 or 1), then 0.
inline constexpr std::uint32_t kConstraintKindPathFollow = 7;
namespace path_follow_param {
inline constexpr std::uint32_t progress = 0;
inline constexpr std::uint32_t align = 1;
inline constexpr std::uint32_t follow_stretch = 2;
}  // namespace path_follow_param
// The flattening tolerance of a path attachment, in character units: the exporter places
// points so that the polyline stays this close to the curve between them, and the
// conformance check compares positions a Path Follow places within it (spec section 18.2).
inline constexpr double kPathFlatteningTolerance = 0.005;
// The turn tolerance of a path attachment's interpolated tangent, in radians: the rotation a
// Path Follow places stays this close to the curve's (its matrix entries are compared within it).
inline constexpr double kPathTurnTolerance = 1e-4;
// The progress channel of a Path Follow entry's track (target kind 2 `constraint`).
inline constexpr std::uint32_t kConstraintChannelProgress = 56;

// Tracks of a control (its value) and of a pose (its weight).
inline constexpr std::uint32_t kControlTargetKind = 8;
inline constexpr std::uint32_t kPoseTargetKind = 9;
inline constexpr std::uint32_t kControlChannelValueX = 40;
inline constexpr std::uint32_t kControlChannelValueY = 41;
inline constexpr std::uint32_t kPoseChannelWeight = 48;

enum class ControlKind : std::uint32_t { slider = 0, region = 1 };
enum class PoseBlend : std::uint32_t { add = 0, multiply = 1, step = 2 };
// How a pose's control mapping composes with the pose's own weight.
enum class PoseDriveMode : std::uint32_t { replace = 0, add = 1, multiply = 2 };

// Table 0: a number (slider) or a pair (region) the game sets.
struct ControlRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  std::uint32_t node;  // ref node (the controller), or none
  std::uint32_t kind;  // ControlKind
  float value_x;       // rest value
  float value_y;
  float minimum_x;
  float maximum_x;
  float minimum_y;
  float maximum_y;
  float neutral_x;
  float neutral_y;
  float step;
};

// Table 1: a pose set (a Poses tag): its poses and the channels they change.
struct PoseSetRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  float strength;
  std::uint32_t first_pose;
  std::uint32_t pose_count;
  std::uint32_t first_target;
  std::uint32_t target_count;
};

// Table 2: a pose. With a control, its weight is
// mode(weight, output_min + (curve_start + (curve_end - curve_start) * t) * (output_max - output_min)),
// t = clamp((value - input_min) / (input_max - input_min), 0, 1).
struct PoseRecord {
  std::uint32_t id;    // str
  std::uint32_t name;  // str
  float weight;        // rest weight, 0 to 1
  std::uint32_t first_value;
  std::uint32_t value_count;
  std::uint32_t control;  // ref control, or none
  std::uint32_t axis;     // 0 value_x, 1 value_y
  std::uint32_t mode;     // PoseDriveMode
  float input_min;
  float input_max;
  float curve_start;
  float curve_end;
  float output_min;
  float output_max;
};

// Table 3: one channel a pose set changes, with its neutral value.
struct PoseTargetRecord {
  std::uint32_t target_kind;  // TargetKind: node or slot
  std::uint32_t target;
  std::uint32_t channel;  // node channel 0 to 5, or slot channel `visible`
  std::uint32_t blend;    // PoseBlend
  float neutral;
};

// Table 4: a pose's value of one target of its set.
struct PoseValueRecord {
  std::uint32_t target;  // index into table 3, inside the pose's set
  float value;
};

// Table 5: the data of a `path` attachment: a polyline in the frame of `node`.
struct PathRecord {
  std::uint32_t node;  // ref node
  std::uint32_t closed;  // bool32
  std::uint32_t first_point;
  std::uint32_t point_count;
};

// Table 6: a point of a path with its normalized arc length and unit tangent.
struct PathPointRecord {
  float x;
  float y;
  float length;  // 0 at the first point to 1 at the last, increasing
  float tangent_x;
  float tangent_y;
};

// Table 7: the path attachment a Path Follow target follows.
struct PathFollowRecord {
  std::uint32_t constraint_target;  // index into CNST table 1
  std::uint32_t attachment;         // ref attachment of kind `path`
};

static_assert(sizeof(ControlRecord) == 52);
static_assert(sizeof(PoseSetRecord) == 28);
static_assert(sizeof(PoseRecord) == 56);
static_assert(sizeof(PoseTargetRecord) == 20);
static_assert(sizeof(PoseValueRecord) == 8);
static_assert(sizeof(PathRecord) == 16);
static_assert(sizeof(PathPointRecord) == 20);
static_assert(sizeof(PathFollowRecord) == 8);

}  // namespace vecto_runtime
