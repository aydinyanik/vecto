#pragma once

// GAME-011: Live Mesh (runtime/spec/format.md, sections "SOLV" and "Live Mesh"). A mesh
// attachment that a solve mesh moves follows Vecto's Mesh solver (runtime/solver): the
// file carries the rest solve mesh, its stiffness and the pin recipe; each solve mesh is
// factored once per Character, on the first pose that shows it or by
// Character::prepare_solve(), and every pose back-substitutes it.

#include <cstdint>
#include <memory>
#include <span>

namespace vecto_runtime {

class Character;
struct LiveMeshState;

// A bone's rest-to-posed map in its binding's space:
//   x' = a * x + c * y + tx,  y' = b * x + d * y + ty.
struct LiveMeshMap {
  double a = 1;
  double b = 0;
  double c = 0;
  double d = 1;
  double tx = 0;
  double ty = 0;
};

// The solver's scratch and solved poses for one caller at a time (every Instance owns one).
// Factors belong to the Character and are shared; a copy gets its own scratch. After the
// first solve of each binding, solving again allocates nothing.
class LiveMeshSolver final {
 public:
  LiveMeshSolver() noexcept;
  explicit LiveMeshSolver(const Character& character);
  ~LiveMeshSolver();
  LiveMeshSolver(const LiveMeshSolver& other);
  LiveMeshSolver& operator=(const LiveMeshSolver& other);
  LiveMeshSolver(LiveMeshSolver&& other) noexcept;
  LiveMeshSolver& operator=(LiveMeshSolver&& other) noexcept;

  // Starts over for `character`, which must outlive the solver.
  void reset(const Character& character);

  // Solves every mesh of binding `binding` (SOLV table 0) for one map per bone of the binding,
  // each bone's Influence already applied, factoring the meshes first when needed.
  void solve(std::uint32_t binding, std::span<const LiveMeshMap> maps) noexcept;

  // Solved position, in the binding space, of vertex `vertex` (relative to its mesh) of solve
  // mesh `mesh` (SOLV table 2), as the last solve of its binding left it.
  void solved_vertex(std::uint32_t mesh, std::uint32_t vertex, double& x, double& y) const noexcept;

  // Where point `point` (relative to the record) of solved-mesh record `solved` (SOLV table 7)
  // goes under the last solve, in the binding space, with the binding's Influence applied.
  void mapped_point(std::uint32_t solved, std::uint32_t point, double& x, double& y) const noexcept;

 private:
  const Character* character_ = nullptr;
  std::unique_ptr<LiveMeshState> state_;
};

}  // namespace vecto_runtime
