#pragma once
#include "puppet_jiggle.hpp"
#include "puppet_mesh.hpp"
#include "vecto/core/puppet_intent.hpp"
#include "vecto/core/puppet_pose.hpp"

#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// One mesh's artwork in the Puppet's space: everything (Combined) or one object.
// The source is built only when its fingerprint misses the coverage cache.
struct PuppetSourcePart final {
  Uuid owner;  // empty when Combined
  std::uint64_t fingerprint{};  // of the source geometry and pixels
  std::function<CoverageSource()> source;
};

// A solved mesh of a Puppet at one frame.
struct PuppetPart final {
  Uuid owner;
  std::shared_ptr<const PuppetMesh> mesh;
  std::shared_ptr<const PuppetSystem> system;
  PuppetPose pose;
  std::vector<std::size_t> pins;  // the intent pins this mesh holds
  // Depth of the artwork each vertex holds: its held pins' In Front, blended by how near
  // (along the mesh) each pin is. Empty when they all share one, which is then `depth_base`.
  std::vector<float> depth;
  double depth_base{};
  // 0 at the mesh's core to 1 at its farthest tip (distance[0]): breaks depth ties so
  // limbs and the outer side of a crease draw over what they fold onto.
  std::shared_ptr<const PuppetReach> spread;
  // Per vertex: the held depth plus the tie-break, what depth() interpolates.
  std::vector<float> order;
};


// A Puppet solved at one frame, shared by its items' point maps, the canvas overlay
// and pin placement.
struct PuppetPlan final {
  std::vector<PuppetPart> parts;
  // Per intent pin: where it sits now, or nothing when it is off the artwork or disabled.
  std::vector<std::optional<Point>> pin_points;
  // Enabled Overlap pins: what lifts folds of the mesh in front (depth()).
  struct Overlap final {
    Point rest{};
    double in_front{}, extent{};
  };
  std::vector<Overlap> overlaps;
  // GAME-011: per part, the Field stiffness its system was factored with (per triangle;
  // empty without Stiffness Fields), so the game exporter stores what Vecto solved.
  std::vector<std::vector<float>> stiffness;
  std::uint64_t fingerprint{};
  std::string problem;  // the first pin or mesh problem, for the Puppet's status
  // The part that maps an object (Per Object), else the single mesh.
  [[nodiscard]] const PuppetPart* part_for(const Uuid& owner) const noexcept;
  [[nodiscard]] Point map(Point rest, const PuppetPart* part) const noexcept;
  // The current turn (degrees) and scale of the artwork around a rest point, so a new
  // Bend or Advanced pin starts holding the pose it lands on.
  [[nodiscard]] std::optional<std::pair<double, double>> turn_at(Point rest) const noexcept;
  // The rest point under a posed point on a part, for placing a pin there.
  [[nodiscard]] std::optional<Point> rest_point(Point posed, const PuppetPart** part = nullptr) const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
  // The depth the held pins give the artwork at a rest point (on `part`, else the
  // topmost mesh there).
  [[nodiscard]] double held_depth(Point rest, const PuppetPart* part = nullptr) const noexcept;
  // How far in front the artwork at a rest point draws: its held depth, lifted by each
  // Overlap pin's In Front fading out over its Extent, plus under one step of the spread
  // tie-break.
  [[nodiscard]] double depth(Point rest, const PuppetPart* part = nullptr) const noexcept;
  // Whether the rest rectangle lies off every mesh (on `part`, else any), more than a
  // mesh spacing away: there the artwork is nearly transparent.
  [[nodiscard]] bool off_mesh(Rect rest, const PuppetPart* part = nullptr) const noexcept;
  // Whether depth() differs anywhere, so the artwork needs stacking.
  [[nodiscard]] bool layered() const noexcept;
};

// What a Jiggle trajectory needs besides the current frame's pose: the Puppet's pins
// and settings and its world placement at other frames, all pure functions of time.
struct PuppetTime final {
  Uuid puppet;
  double frame{};
  double fps{30};
  std::int64_t start{};  // playback start less the Pre-roll
  std::function<PuppetIntent(std::int64_t)> intent_at;
  std::function<AffineTransform(std::int64_t)> world_at;
  std::uint64_t history{};  // hash of every track and value the trajectory reads
};

// Bounded per-evaluator memo of coverages, meshes and factored systems: moving pins
// reuses all three; editing the artwork reuses the systems' factor only when the
// coverage comes out the same.
class PuppetCache final {
public:
  template<class Value>
  struct Store final {
    std::size_t limit{};
    std::list<std::pair<std::uint64_t, std::shared_ptr<const Value>>> entries;
    std::shared_ptr<const Value> find(std::uint64_t key);
    void put(std::uint64_t key, std::shared_ptr<const Value> value);
  };
  Store<PuppetCoverage> coverages{8, {}};
  Store<PuppetMesh> meshes{16, {}};
  Store<PuppetSystem> systems{16, {}};
  Store<PuppetReach> reaches{16, {}};
  // Jiggle trajectories by Puppet and mesh (part index).
  std::list<std::pair<std::pair<Uuid, std::size_t>, PuppetJiggleHistory>> jiggles;
  PuppetJiggleHistory& jiggle(const Uuid& puppet, std::size_t part);
};

// `stiffness` samples the Puppet's Stiffness Fields (0..1) at rest points; empty
// without them.
[[nodiscard]] std::shared_ptr<const PuppetPlan> prepare_puppet(const PuppetIntent& intent,
                                                               std::span<const PuppetSourcePart> parts,
                                                               PuppetCache& cache,
                                                               const std::function<double(Point)>& stiffness = {},
                                                               const PuppetTime* time = nullptr);
// Places and solves `intent`'s pins on already meshed `parts` (owner and mesh set).
// `placement`, when given, names each pin's part; a pin whose part does not hold it is
// dropped. `problem` is the meshing problem carried into the plan.
[[nodiscard]] std::shared_ptr<const PuppetPlan> pose_puppet_parts(std::vector<PuppetPart> parts,
                                                                  const PuppetIntent& intent, PuppetCache& cache,
                                                                  const std::function<double(Point)>& stiffness = {},
                                                                  const PuppetTime* time = nullptr,
                                                                  std::span<const std::size_t> placement = {},
                                                                  std::string problem = {});
// The mesh of a coverage at the options, built only on a cache miss.
[[nodiscard]] std::shared_ptr<const PuppetMesh> cached_puppet_mesh(const PuppetCoverage& coverage,
                                                                   const PuppetMeshOptions& options, PuppetCache& cache,
                                                                   std::string& problem);
// The solver's ParallelRunner on Vecto's shared thread pool (parallel_work).
[[nodiscard]] ParallelRunner puppet_parallel_runner() noexcept;
}  // namespace vecto::core
