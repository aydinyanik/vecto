#pragma once

#include "vecto/core/puppet_mesh_data.hpp"
#include "vecto/core/puppet_types.hpp"
#include "vecto/geometry/sparse_ldlt.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace vecto::core {

// A pin resolved onto a mesh: where its rest point lies and its sampled values.
struct PuppetMeshPin final {
  PuppetPinType type{PuppetPinType::position};
  PuppetMeshLocation where;
  Point rest{};
  Point position{};
  double rotation{};  // degrees
  double scale{1};
  double amount{};
  double extent{};
  double in_front{};
};

// Everything that is fixed while pins only move: the mesh's active unknowns, its
// per-triangle stiffness and the prefactored as-rigid- and as-similar-as-possible
// systems. Built once per mesh, pin set, pin types, rest points and starch.
struct PuppetSystem final {
  std::shared_ptr<const PuppetMesh> mesh;
  std::uint64_t key{};
  std::vector<std::int32_t> unknown_of;  // vertex -> unknown, -1 when its island has no driving pin
  std::vector<std::uint32_t> vertex_of;
  std::vector<double> weights;               // per triangle: area x stiffness
  std::vector<std::array<Point, 3>> gradients;  // per triangle corner
  // Bend/Advanced pins: per triangle, the pins holding its turn and their weight factors.
  std::vector<std::vector<std::pair<std::uint32_t, double>>> turns;
  std::vector<std::uint8_t> anchored;  // per pin: 1 placed, 2 weakly held at rest, 0 neither
  std::vector<double> bias;            // per island: pull of the as-similar system toward rest
  double penalty{};
  geometry::SparseLdlt rigid;    // one coordinate
  geometry::SparseLdlt similar;  // both coordinates, interleaved
  [[nodiscard]] std::size_t bytes() const noexcept;
};

// The stable part of the pins (types, rest locations and starch) that a system
// depends on; the pins' positions, turns and scales do not change it.
[[nodiscard]] std::uint64_t puppet_system_key(const PuppetMesh& mesh, std::span<const PuppetMeshPin> pins,
                                              PuppetEngine engine) noexcept;
// `stiffness` (per triangle, 0..1, or empty) is the binding's Field stiffness; callers
// fold it into the system key. Null when the system cannot be factored.
[[nodiscard]] std::shared_ptr<const PuppetSystem> build_puppet_system(std::shared_ptr<const PuppetMesh> mesh,
                                                                      std::span<const PuppetMeshPin> pins,
                                                                      PuppetEngine engine,
                                                                      std::span<const float> stiffness = {});

// A solved pose: every vertex's position and the linear map of its neighbourhood
// (row-major 2x2), so points between vertices follow smoothly.
struct PuppetPose final {
  std::vector<Point> positions;
  std::vector<std::array<double, 4>> linear;
  // Placing pins land exactly where they are dragged: each adds its residual (rest
  // point, offset) fading out over `pin_reach` around it (puppet_hold_pins).
  std::vector<std::array<Point, 2>> pins;
  double pin_reach{};
  [[nodiscard]] std::size_t bytes() const noexcept { return positions.size() * 16 + linear.size() * 32 + pins.size() * 32; }
};

// Runs work in parallel for the solver: run(context, count, work, task, task_context)
// calls task(task_context, i) for every i below count and returns when all ran; `work`
// estimates their total cost. The tasks write disjoint data, so the result does not
// depend on how they are spread. Without `run` they run one after another in the caller.
// Vecto passes its thread pool (puppet_parallel_runner); a game engine may pass its job system.
struct ParallelRunner final {
  using Task = void (*)(void* task_context, std::size_t index);
  void (*run)(void* context, std::size_t count, std::size_t work, Task task, void* task_context){};
  void* context{};
};

// Scratch buffers of solve_puppet. Reused from frame to frame, they stop allocating once
// they have held the largest system solved; one workspace per thread solving at once.
// Their contents are the solver's and mean nothing between calls.
struct PuppetWorkspace final {
  struct Triangle final {
    std::array<std::uint32_t, 3> vertex, unknown;
    std::array<double, 4> held;  // the pins' weighted turns
  };
  std::vector<std::array<double, 4>> turn;      // per pin
  std::vector<double> similar;                  // as-similar right-hand side, then solution
  std::array<std::vector<double>, 2> anchor;    // the pins' part of the rigid right-hand sides
  std::array<std::vector<double>, 2> sides;     // rigid right-hand sides, then solutions
  std::vector<Triangle> active;
  std::vector<std::size_t> index;               // active triangle -> mesh triangle
  std::vector<std::array<Point, 3>> shares;     // per active triangle corner
  std::array<std::vector<double>, 2> scratch;   // sparse solves, one per parallel solve
  std::vector<double> area;                     // puppet_pose_linear
  std::vector<std::array<double, 4>> sum;
  std::vector<std::array<Point, 2>> targets;    // pose_puppet_part: placing pins held
};

// Solves the pins (in the order the system was built with) into `pose`, reusing its
// storage and `workspace`: once both are warm, a solve allocates nothing.
void solve_puppet(const PuppetSystem& system, std::span<const PuppetMeshPin> pins, PuppetEngine engine,
                  std::uint32_t refinement, PuppetWorkspace& workspace, PuppetPose& pose,
                  const ParallelRunner& runner = {});
// The same into a new pose, with its own scratch.
[[nodiscard]] PuppetPose solve_puppet(const PuppetSystem& system, std::span<const PuppetMeshPin> pins,
                                      PuppetEngine engine, std::uint32_t refinement,
                                      const ParallelRunner& runner = {});
// Recomputes a pose's per-vertex linear maps from its positions: each vertex's map is
// the area-weighted mean of its triangles' gradients.
void puppet_pose_linear(const PuppetSystem& system, PuppetPose& pose, PuppetWorkspace& workspace);
void puppet_pose_linear(const PuppetSystem& system, PuppetPose& pose);

// Records each placing pin's residual between its target and the smooth map, so the
// map passes exactly through the pins.
void puppet_hold_pins(const PuppetMesh& mesh, PuppetPose& pose, std::span<const std::array<Point, 2>> targets);
// Where a rest point goes under a pose (inside the mesh, or beyond it from the
// nearest outline point), and back.
[[nodiscard]] Point puppet_map_point(const PuppetMesh& mesh, const PuppetPose& pose, Point rest) noexcept;
[[nodiscard]] std::optional<Point> puppet_rest_point(const PuppetMesh& mesh, const PuppetPose& pose, Point posed) noexcept;

}  // namespace vecto::core
