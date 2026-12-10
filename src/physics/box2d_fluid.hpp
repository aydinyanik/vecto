#pragma once
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "box2d_constraint_response.hpp"
#include "flip_fluid_boundaries.hpp"
#include "flip_granular.hpp"
#include <span>
#include <unordered_map>

namespace vecto::core {
// One liquid or granular domain owned by the per-artboard World. Every
// successful substep commits one pressure impulse, one native step and one
// matching immutable particle state.
class Box2dFluid final {
 public:
  // The scheduler, when present, splits independent particle/face work across lanes.
  // Colliders are the compiled bodies in definition order, followed by Breakable
  // fragments; World changes the list only between ticks. Disabled bodies (broken
  // sources, lost debris) keep their index but have no boundary.
  Box2dFluid(const PhysicsDefinition&, PhysicsFluidMaterial, const std::vector<b2BodyId>& colliders, b2WorldId,
             physics::Box2dContactTuning, class Box2dTaskScheduler* = nullptr);
  [[nodiscard]] PhysicsFluidMaterial material() const noexcept { return material_; }
  [[nodiscard]] const PhysicsFluidDefinition& domain() const { return *definition_.fluid_domain(material_); }
  void inputs(double frame);
  std::uint32_t substeps(std::uint32_t minimum) const;
  // Nothing is committed unless the result is solved; a CFL overrun or an
  // unsettled contact set asks the caller to retry with a shorter step.
  enum class Solve { solved, cancelled, subdivide };
  Solve solve(std::stop_token, PhysicsFrame&, double dt,
             const std::function<void(physics::flip::Boundaries&,double)>& material, bool finest = false);
  // Withdraws the last solved impulses when a later domain of the same
  // substep needs a shorter step; the substep is then solved again.
  void revert();
  void finish(PhysicsFrame&,double dt);
  // Live particles of the coupled particle systems, at fixed-tick boundaries.
  // The runtime keeps emission, lifetime and appearance; the domain owns motion.
  struct Population final {
    std::span<Particle> particles;
    bool document_gravity{};
  };
  // Tick start: births join, deaths leave, and the tick's particle forces
  // (minus the document gravity the domain applies itself) add to grains.
  void absorb(std::span<const Population>, double tick_seconds);
  // After native integration: grains write their solved motion back.
  void release(std::span<const Population>, double tick_seconds);
  // Before a tick is captured: grains of particles that died this tick leave.
  void prune(std::span<const Population>);
  [[nodiscard]] std::shared_ptr<const std::vector<PhysicsFluidParticle>> capture() const { return particles_; }
  [[nodiscard]] std::shared_ptr<const PhysicsFluidShards> shards() const;
  [[nodiscard]] double activation_frame() const;
  // Whether this tick advanced and retains Data Gradient particle state.
  [[nodiscard]] bool records_data() const noexcept { return settings_.record_data; }
  [[nodiscard]] std::size_t retained_bytes() const;
  // `bodies`, when given, receives each solid's native body (b2StoreBodyId).
  [[nodiscard]] std::vector<PhysicsFluidSolid> boundaries(std::vector<std::uint64_t>* bodies = nullptr) const;
  // Boundary bodies and vertices the current colliders use of the shared budget.
  struct Load final { std::size_t bodies{}, vertices{}; };
  [[nodiscard]] Load boundary_load() const;
 private:
  const PhysicsDefinition& definition_;
  PhysicsFluidMaterial material_;
  const std::vector<b2BodyId>& bodies_;
  b2WorldId world_;
  physics::Box2dContactTuning contact_tuning_;
  physics::flip::Settings settings_;
  std::shared_ptr<const std::vector<PhysicsFluidParticle>> particles_;
  std::size_t scratch_bytes_{};
  std::size_t active_interval_{static_cast<std::size_t>(-1)};
  bool enabled_{true};
  physics::flip::Boundaries pending_boundaries_;
  std::vector<PhysicsFluidParticle> pending_particles_;
  physics::flip::GranularState granular_, pending_granular_;
  std::vector<std::pair<std::size_t,physics::response::Motion>> applied_;
  // Emitted grain ID -> particle index after the latest absorb, and the
  // metric velocity each grain last wrote back to its runtime particle.
  std::unordered_map<std::uint64_t,std::size_t> emitted_;
  std::unordered_map<std::uint64_t,Point> written_;
  // Emitted grains that left through an open side since the last release.
  std::unordered_map<std::uint64_t,PhysicsFluidParticle> departed_;
  [[nodiscard]] physics::flip::Boundaries capture_boundaries(double dt) const;
  void capture_constraints(physics::flip::Boundaries&,double dt) const;
  void clip_seed(std::vector<PhysicsFluidParticle>&) const;
  // Liquid past an open side leaves the domain; emitted grains return to their
  // particle system, which keeps moving them as ordinary particles.
  void leave_open_sides(std::vector<PhysicsFluidParticle>&);
  // A particle exactly on a grid line gives one face of its own cell no mass.
  // Entering particles (shard centroids, emitter edges) move off such lines.
  [[nodiscard]] Point off_grid(Point) const;
};
// Stable domain ID of a particle-system particle; never collides with seeds.
[[nodiscard]] std::uint64_t fluid_particle_id(const ParticleIdentity&) noexcept;
} // namespace vecto::core
