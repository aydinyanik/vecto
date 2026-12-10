#pragma once

// GAME-011: records of the SOLV chunk (runtime/spec/format.md, section "SOLV"). Like
// format.hpp, records are flat sequences of little-endian fields; `double` fields are
// IEEE 754 binary64 at offsets that are multiples of 8. Field order and sizes are
// normative.

#include <cstdint>

namespace vecto_runtime {

// Rigid solver passes of a binding, at most (Vecto's Refinement range).
inline constexpr std::uint32_t kMaximumRefinement = 64;

// Values of the solver's own enumerations (runtime/solver, puppet_types.hpp).
enum class SolveEngine : std::uint32_t { rigid = 0, flexible = 1 };
enum class SolvePinType : std::uint32_t { position = 0, advanced = 3 };

// SOLV table 0: one record per Live Mesh binding.
struct SolveBindingRecord {
  std::uint32_t node;  // ref node: the binding space follows this node's carried frame
  std::uint32_t engine;
  std::uint32_t refinement;
  std::uint32_t first_bone;
  std::uint32_t bone_count;
  std::uint32_t first_mesh;
  std::uint32_t mesh_count;
  std::uint32_t reserved;
  double influence;  // the binding's Influence: 0 leaves its artwork at rest
  // The binding space in the node's carried frame (x' = a·x + c·y + tx, y' = b·x + d·y + ty).
  double space_a;
  double space_b;
  double space_c;
  double space_d;
  double space_tx;
  double space_ty;
};

// SOLV table 1: a node that holds the binding's meshes through pins.
struct SolveBoneRecord {
  std::uint32_t node;  // ref node (a bone)
  std::uint32_t reserved;
  double influence;  // eases the bone's map toward rest below 1
  double in_front;   // the bone's In Front at rest, given to its pins
  // Maps a point of the binding space at rest into the node's carried frame at rest.
  double bind_a;
  double bind_b;
  double bind_c;
  double bind_d;
  double bind_tx;
  double bind_ty;
};

// SOLV table 2: one solve mesh. Its vertices, triangles, outline edges and pins follow
// those of the previous mesh without gaps.
struct SolveMeshRecord {
  std::uint32_t first_vertex;
  std::uint32_t vertex_count;
  std::uint32_t first_triangle;
  std::uint32_t triangle_count;
  std::uint32_t first_edge;
  std::uint32_t edge_count;
  std::uint32_t first_pin;
  std::uint32_t pin_count;
  std::uint32_t components;  // disconnected islands of the mesh
  std::uint32_t reserved;
  double spacing;  // the mesh's edge spacing in units
};

// SOLV table 3: rest position of a solve-mesh vertex in the binding space.
struct SolveVertexRecord {
  double x;
  double y;
  std::uint32_t component;
  std::uint32_t reserved;
};

// SOLV table 4: a triangle (vertex indices relative to its mesh) and its stiffness.
struct SolveTriangleRecord {
  std::uint32_t a;
  std::uint32_t b;
  std::uint32_t c;
  float stiffness;  // 0 to 1, the binding's Stiffness Fields sampled at rest
};

// SOLV table 5: an outline edge (vertex indices relative to its mesh).
struct SolveEdgeRecord {
  std::uint32_t a;
  std::uint32_t b;
};

// SOLV table 6: one pin of the pin recipe.
struct SolvePinRecord {
  std::uint32_t bone;      // index into the binding's bones
  std::uint32_t type;      // SolvePinType
  std::uint32_t triangle;  // relative to its mesh: the triangle holding `rest`
  std::uint32_t reserved;
  double rest_x;
  double rest_y;
  double weight[3];  // barycentric weights of `rest` in `triangle`
};

// SOLV table 7: a mesh attachment's mesh (MESH table 0) that a solve mesh moves.
struct SolvedMeshRecord {
  std::uint32_t mesh;   // ref mesh
  std::uint32_t solve;  // ref solve mesh (table 2)
  std::uint32_t first_point;  // one point per vertex of the mesh, in vertex order
  std::uint32_t reserved;
};

// SOLV table 8: where a render vertex sits, as a rest point of the binding space.
struct SolvePointRecord {
  double x;
  double y;
};

static_assert(sizeof(SolveBindingRecord) == 88);
static_assert(sizeof(SolveBoneRecord) == 72);
static_assert(sizeof(SolveMeshRecord) == 48);
static_assert(sizeof(SolveVertexRecord) == 24);
static_assert(sizeof(SolveTriangleRecord) == 16);
static_assert(sizeof(SolveEdgeRecord) == 8);
static_assert(sizeof(SolvePinRecord) == 56);
static_assert(sizeof(SolvedMeshRecord) == 16);
static_assert(sizeof(SolvePointRecord) == 16);

}  // namespace vecto_runtime
