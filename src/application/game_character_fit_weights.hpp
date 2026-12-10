#pragma once
// GAME-013: what the corrections fit (game_character_corrections.cpp) and the weight fit
// (game_character_fit_weights.cpp) share: affine helpers, a corrected mesh being fitted, a
// posed sample of the runtime's Live Mesh (the truth: Vecto's Mesh solver, bit for bit on
// the same machine), the weight fit and the skinning the runtime performs.
#include "vecto_runtime/instance.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::application::corrections {

// x' = a·x + c·y + tx, y' = b·x + d·y + ty, stored as a, b, c, d, tx, ty.
using Affine = std::array<double, 6>;
using Point2 = std::array<double, 2>;

[[nodiscard]] Affine compose(const Affine& m, const Affine& n) noexcept;  // m · n
[[nodiscard]] Affine inverse(const Affine& m) noexcept;                   // identity when singular
[[nodiscard]] Point2 apply(const Affine& m, double x, double y) noexcept;

// One mesh attachment being fitted: its MESH record, its rest vertices (binding space of the
// mesh node), the nodes that skin it (the binding's bones) with their inverse bind matrices
// (rounded to the stored 32-bit floats), and the fitted weights.
struct FitMesh final {
  std::uint32_t mesh{};
  std::uint32_t node{};  // the MESH record's node: the binding space
  std::vector<Point2> rest;
  std::vector<std::uint32_t> bones;
  std::vector<double> lengths;  // per bone: its rest length (for the distance to its segment)
  std::vector<Affine> binds;
  std::vector<std::array<std::uint8_t, 4>> influences;  // per vertex: index into bones, 255 unused
  std::vector<std::array<float, 4>> weights;
};

// One pose of the truth: every node's carried and joint frames (double precision, after the
// constraint program) and each fitted mesh's render vertices in character space.
struct PoseSample final {
  enum class Kind { rest, action, sweep, random };
  Kind kind{Kind::rest};
  std::uint32_t action{vecto_runtime::kNone};  // index in the posed character's actions
  double frame{};
  std::uint32_t driver{};  // sweep: the driver and its grid point
  std::uint32_t grid{};
  std::vector<Affine> carried, joint;
  std::vector<std::vector<Point2>> vertices;  // per fitted mesh, per vertex
  std::vector<double> drivers;  // the drivers' values in this pose (filled by the fit)
};

// Poses `instance` at `frame` of action `action` (kNone: the setup pose) and fills `out`'s
// frames and the vertices of `meshes` as drawn. False when a mesh is not drawn.
bool sample_pose(vecto_runtime::Instance& instance, vecto_runtime::Pose& scratch, std::uint32_t action, double frame,
                 std::span<const FitMesh> meshes, PoseSample& out);

// Linear skinning as the runtime performs it: vertex `vertex` of `mesh` moved by the offset
// (dx, dy) in its binding space, in `pose`. `linear` receives the 2×2 part (a, b, c, d) of the
// map, which the offset goes through.
[[nodiscard]] Point2 skin(const FitMesh& mesh, std::size_t mesh_index, const PoseSample& pose, std::size_t vertex,
                          double dx, double dy, std::array<double, 4>* linear = nullptr) noexcept;

// Fits `mesh.influences` and `mesh.weights`: for each vertex up to four of its bones, nearest
// to the vertex by distance to their rest segments, with non-negative weights summing to one
// that make linear skinning match the truth best, in the least-squares sense, over `poses`.
// `mesh_index` is the mesh's index in each pose's vertex lists.
void fit_weights(FitMesh& mesh, std::size_t mesh_index, std::span<const PoseSample> poses);

}  // namespace vecto::application::corrections
