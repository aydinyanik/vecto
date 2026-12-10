#pragma once

// GAME-014: records of the CFOL chunk (runtime/spec/format.md, section "Curve Follow"). Like
// format.hpp, records are flat sequences of little-endian fields; `double` fields are IEEE 754
// binary64 at offsets that are multiples of 8. Field order and sizes are normative.

#include <cstdint>

namespace vecto_runtime {

// Bones of one Curve Follow binding, at most (Vecto's limit).
inline constexpr std::uint32_t kMaximumFollowBones = 64;

// CFOL table 0: one record per Curve Follow binding.
struct FollowBindingRecord {
  std::uint32_t node;  // ref node: the binding space follows this node's carried frame
  std::uint32_t first_bone;
  std::uint32_t bone_count;
  std::uint32_t reserved;
  double start_width;  // the width factor at the route's start and end, blended along it
  double end_width;
  double influence;  // the binding's Influence: 0 leaves its artwork at rest
  // The binding space in the node's carried frame (x' = a·x + c·y + tx, y' = b·x + d·y + ty).
  double space_a;
  double space_b;
  double space_c;
  double space_d;
  double space_tx;
  double space_ty;
};

// CFOL table 1: one Bone of a binding's route, root to tip.
struct FollowBoneRecord {
  std::uint32_t node;  // ref node (a bone); the next route bone is a descendant of it
  std::uint32_t reserved;
  // The Bone at rest in the binding space, as Vecto captured it at Bind: pivot, axis angle
  // (radians) and length.
  double rest_x;
  double rest_y;
  double rest_angle;
  double rest_length;
  // Where Vecto's pivot of the Bone sits in the node's joint frame, and the Bone's length:
  // its posed tip is at (pivot_x + length · stretch, pivot_y) in that frame.
  double pivot_x;
  double pivot_y;
  double length;
};

// CFOL table 2: a mesh attachment's mesh (MESH table 0) that a binding moves.
struct FollowedMeshRecord {
  std::uint32_t mesh;     // ref mesh
  std::uint32_t binding;  // ref table 0
  std::uint32_t first_point;  // one point per vertex of the mesh, in vertex order
  std::uint32_t reserved;
};

// CFOL table 3: where a render vertex sits, as a rest point of the binding space.
struct FollowPointRecord {
  double x;
  double y;
};

static_assert(sizeof(FollowBindingRecord) == 88);
static_assert(sizeof(FollowBoneRecord) == 64);
static_assert(sizeof(FollowedMeshRecord) == 16);
static_assert(sizeof(FollowPointRecord) == 16);

}  // namespace vecto_runtime
