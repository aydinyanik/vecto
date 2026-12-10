#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
// Retained display state only; the solver always continues from its live state.
// Identity (ID/area) is shared while the fill is unchanged, and single-precision
// motion keeps about three times as many cached ticks within the same budget.
struct FluidIdentity { std::uint64_t id{}; double area{}; };
struct FluidMotion { float x{}, y{}, vx{}, vy{}, angle{}; };
// Data Gradient state, retained only while the fluid records it.
struct FluidDisplayState { float age{}, foam{}, dvx{}, dvy{}; };
struct FluidSnapshot {
  std::shared_ptr<const std::vector<FluidIdentity>> identity;
  std::vector<FluidMotion> motion;
  std::vector<FluidDisplayState> display; // empty, or one per motion entry
  std::shared_ptr<const PhysicsFluidShards> shards;
  double activation_frame{};
  PhysicsFluidParticle particle(std::size_t i) const {
    const auto& m=motion[i];const auto& k=(*identity)[i];
    const auto d=display.empty()?FluidDisplayState{}:display[i];
    return {{m.x,m.y},{m.vx,m.vy},k.area,k.id,m.angle,d.age,d.foam,{d.dvx,d.dvy}};
  }
};
// Both material domains of one fixed tick. Solids are shared by the domains.
struct FluidTick {
  std::array<std::optional<FluidSnapshot>,2> domains; // liquid, granular
  std::vector<PhysicsFluidSolid> solids;
  // Native body of each solid. Breakable fragments change the list between ticks;
  // a changed list is a discrete boundary, like a changed fill.
  std::vector<std::uint64_t> solid_bodies;
};
[[nodiscard]] std::size_t fluid_tick_bytes(const FluidTick&);
// Reuses `identity` while the particle IDs and areas are unchanged, so cached
// ticks of one fill share their identity table.
[[nodiscard]] FluidSnapshot capture_fluid_snapshot(const std::vector<PhysicsFluidParticle>&,
    std::shared_ptr<const std::vector<FluidIdentity>>& identity, bool display);
// `frame` is the requested timeline frame; the age restarts at each activation.
[[nodiscard]] PhysicsFluidFrame interpolate_fluid(const PhysicsDefinition&, PhysicsFluidMaterial,
    const FluidTick& a, std::int64_t first, const FluidTick& b, std::int64_t last, double blend, double frame);
} // namespace vecto::core
