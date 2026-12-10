#pragma once
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
// A FLIP domain is liquid or granular. Each artboard world owns at most one of each.
enum class PhysicsFluidMaterial : std::uint8_t { liquid, granular };
// Compiled simulation input/output, not authored document state. Coordinates and
// velocities use metres, y up, relative to the domain's metric origin; area is m².
struct PhysicsFluidParticle final {
  Point position{}, velocity{};
  double area{};
  std::uint64_t id{};
  double angle{}; // radians, counter-clockwise in metric axes; integrated local spin
  // Display state for Data Gradient fills: seconds since the particle entered the
  // domain, and whitewater foam in [0,1] that forms in fast, turbulent flow near
  // the surface and fades over the Foam Lifetime.
  double age{}, foam{};
  // Velocity smoothed over the Data Time Smoothing constant: speed and spin
  // colours read it, so per-step particle jitter does not flicker. Display only.
  Point display_velocity{};
  bool operator==(const PhysicsFluidParticle&) const = default;
};
// Particle-system grains carry this bit; seeded domain particles never do.
inline constexpr std::uint64_t kFluidEmittedParticleBit = std::uint64_t{1} << 63;
struct PhysicsFluidSettings {
  int columns{32}, rows{24};
  double cell_size{.125}, density{1000}, flip_ratio{.95};
  int pressure_iterations{400};
  double pressure_tolerance{1e-7};
  int constraint_iterations{16};
  PhysicsFluidMaterial material{PhysicsFluidMaterial::liquid};
  // Granular only: Coulomb friction coefficient tan(friction angle), and the
  // cohesive yield stress in units of one cell's hydrostatic load rho*|g|*h.
  double friction{}, cohesion{};
  // Foam forms above this speed (m/s) and decays with this time constant (s).
  double foam_speed{2}, foam_lifetime{1.5};
  double data_time_smoothing{.5}; // seconds; the display velocity's time constant
  bool record_data{}; // advance age, foam and display velocity at all
  bool operator==(const PhysicsFluidSettings&) const = default;
};
inline constexpr std::size_t kFluidMaxCells = 16'384;
inline constexpr std::size_t kFluidMaxParticles = 65'536;
inline constexpr std::size_t kFluidMaxScratchBytes = 32 * 1024 * 1024;
// Exact source-shape pieces for seamless shape-to-domain release. Each shard is
// the source fill inside its particle's Voronoi cell, relative to the particle's
// rest position, in metric y-up axes. Contours keep nonzero winding (holes
// negative). Outline pieces are the source strokes inside the same cell.
struct PhysicsFluidShards final {
  struct Shard final {
    std::uint64_t id{};
    std::uint32_t source{};            // index into sources
    std::uint32_t first_contour{}, contour_end{};
    std::uint32_t first_outline{}, outline_end{};
    bool operator==(const Shard&) const = default;
  };
  std::vector<Uuid> sources;           // shape nodes whose paint the shards keep
  std::vector<Shard> shards;
  std::vector<std::uint32_t> contour_ends, outline_ends; // exclusive point offsets
  std::vector<Point> contour_points, outline_points;
  // Call once after the shards are complete; the published table is immutable
  // and read concurrently, so lookups never build state.
  void build_index() {
    index_.clear();index_.reserve(shards.size());
    for(std::size_t i=0;i<shards.size();++i)index_.emplace(shards[i].id,i);
  }
  [[nodiscard]] const Shard* find(std::uint64_t id) const {
    const auto found=index_.find(id);return found==index_.end()?nullptr:&shards[found->second];
  }
  [[nodiscard]] std::size_t bytes() const {
    return sizeof(*this)+sources.capacity()*sizeof(Uuid)+shards.capacity()*sizeof(Shard)+
        (contour_ends.capacity()+outline_ends.capacity())*sizeof(std::uint32_t)+
        (contour_points.capacity()+outline_points.capacity())*sizeof(Point)+index_.size()*32;
  }
  bool operator==(const PhysicsFluidShards& other) const {
    return sources==other.sources&&shards==other.shards&&contour_ends==other.contour_ends&&
        outline_ends==other.outline_ends&&contour_points==other.contour_points&&outline_points==other.outline_points;
  }
 private:
  std::unordered_map<std::uint64_t,std::size_t> index_;
};
struct PhysicsFluidDefinition final {
  struct Activation final {
    double frame{};
    bool enabled{true}; // particle systems join only enabled intervals
    std::vector<PhysicsFluidParticle> seed;
    std::shared_ptr<const PhysicsFluidShards> shards; // null without shape sources
    bool operator==(const Activation& other) const {
      return frame==other.frame&&enabled==other.enabled&&seed==other.seed&&
          (shards==other.shards||(shards&&other.shards&&*shards==*other.shards));
    }
  };
  Uuid owner;
  Point metric_origin{}; // relative to PhysicsWorldIntent::origin, in metric axes
  PhysicsFluidSettings settings;
  std::vector<PhysicsFluidParticle> seed;
  std::vector<Activation> activations;
  // Particle systems whose live particles join this domain; the runtime keeps
  // emission, lifetime and appearance while the domain owns their motion.
  std::vector<Uuid> particle_systems;
  bool operator==(const PhysicsFluidDefinition&) const = default;
};
struct PhysicsFluidSolid final {
  std::vector<Point> vertices;
  Point center{};
  double angle{};
  bool deforming{};
  bool operator==(const PhysicsFluidSolid&) const = default;
};
struct PhysicsFluidFrame final {
  Uuid owner, artboard;
  PhysicsFluidMaterial material{PhysicsFluidMaterial::liquid};
  Point metric_origin{};
  std::int64_t first_tick{}, last_tick{};
  double blend{};
  double age{}; // seconds since the current activation
  std::vector<PhysicsFluidParticle> particles;
  std::vector<PhysicsFluidSolid> solids;
  std::shared_ptr<const PhysicsFluidShards> shards;
  bool operator==(const PhysicsFluidFrame& other) const {
    return owner==other.owner&&artboard==other.artboard&&material==other.material&&
        metric_origin==other.metric_origin&&first_tick==other.first_tick&&last_tick==other.last_tick&&
        blend==other.blend&&age==other.age&&particles==other.particles&&solids==other.solids&&shards==other.shards;
  }
};
} // namespace vecto::core
