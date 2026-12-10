#pragma once

// GAME-010: records of the MESH and WGHT chunks (runtime/spec/format.md, sections
// "MESH" and "WGHT"). Like format.hpp, every record is a flat sequence of 4-byte
// little-endian fields; field order and sizes are normative.

#include <cstdint>

namespace vecto_runtime {

// Influence slot of a vertex weight that holds no bone.
inline constexpr std::uint32_t kUnusedInfluence = 0xFFu;
inline constexpr std::uint32_t kMaximumSkinBones = 255;
inline constexpr std::uint32_t kInfluencesPerVertex = 4;

// MESH table 0: one record per mesh attachment, in the order of the mesh attachments.
struct MeshRecord {
  std::uint32_t region;  // ref region: atlas image the UVs address
  std::uint32_t node;    // ref node: the binding space (the node's carried frame)
  std::uint32_t first_vertex;
  std::uint32_t vertex_count;
  std::uint32_t first_triangle;
  std::uint32_t triangle_count;
  float color_r;
  float color_g;
  float color_b;
  float color_a;
};

// MESH table 1: rest position in the binding space and image texel of the region.
struct MeshVertexRecord {
  float x;
  float y;
  float u;  // 0 to region width
  float v;  // 0 to region height
};

// MESH table 2: vertex indices relative to the mesh's first vertex.
struct MeshTriangleRecord {
  std::uint32_t a;
  std::uint32_t b;
  std::uint32_t c;
};

// WGHT table 0: the weights of one mesh.
struct SkinRecord {
  std::uint32_t mesh;  // ref mesh (MESH table 0)
  std::uint32_t first_bone;
  std::uint32_t bone_count;
  std::uint32_t first_weight;  // one weight record per vertex of the mesh
};

// WGHT table 1: a node that moves the mesh and its inverse bind matrix, which maps a
// rest position of the binding space into the node's carried frame at rest.
struct SkinBoneRecord {
  std::uint32_t node;  // ref node
  float bind_a;
  float bind_b;
  float bind_c;
  float bind_d;
  float bind_tx;
  float bind_ty;
};

// WGHT table 2: up to four influences of one vertex. Byte k of `bones` is the skin
// bone of influence k, or kUnusedInfluence; `weight[k]` is its share.
struct VertexWeightRecord {
  std::uint32_t bones;
  float weight[4];
};

static_assert(sizeof(MeshRecord) == 40);
static_assert(sizeof(MeshVertexRecord) == 16);
static_assert(sizeof(MeshTriangleRecord) == 12);
static_assert(sizeof(SkinRecord) == 16);
static_assert(sizeof(SkinBoneRecord) == 28);
static_assert(sizeof(VertexWeightRecord) == 20);

// Skin bone of influence `slot` (0 to 3) of a weight record.
constexpr std::uint32_t influence_bone(const VertexWeightRecord& record, std::uint32_t slot) noexcept {
  return (record.bones >> (slot * 8)) & 0xFFu;
}

}  // namespace vecto_runtime
