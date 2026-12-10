#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"
#include "vecto/core/particle_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/geometry/path_gradient.hpp"
#include <functional>
#include <memory>
#include <span>
#include <stop_token>

namespace vecto::core {
struct DrawItem;
struct ParticleEmitterGeometry;

// Interned system/stream pair shared by every particle born from it, with the
// identity hashes particles previously recomputed from both strings.
struct ParticleOrigin final {
  Uuid system, stream;
  std::uint64_t random_key{};     // particle_random basis
  std::uint32_t render_prefix{};  // FNV-1a over system, stream
  std::uint32_t force_prefix{};   // FNV-1a over system, 0xff, stream, 0xff
  std::uint64_t graph_prefix{};   // 64-bit FNV-1a over system, stream
};
// Equal pairs return the same immutable origin for the process lifetime.
[[nodiscard]] const ParticleOrigin* intern_particle_origin(const Uuid& system, const Uuid& stream);
// A particle's stable identity: no per-particle strings, so populations copy,
// sort and compare without allocation. Equality is value equality (interned).
struct ParticleIdentity final {
  const ParticleOrigin* origin{};
  std::uint64_t ordinal{};
  ParticleIdentity() = default;
  ParticleIdentity(const ParticleOrigin* origin, std::uint64_t ordinal) noexcept : origin(origin), ordinal(ordinal) {}
  ParticleIdentity(const Uuid& system, const Uuid& stream, std::uint64_t ordinal)
      : origin(intern_particle_origin(system, stream)), ordinal(ordinal) {}
  [[nodiscard]] const Uuid& system() const noexcept;
  [[nodiscard]] const Uuid& stream() const noexcept;
  friend bool operator==(const ParticleIdentity&, const ParticleIdentity&) = default;
  // Canonical order: system, stream, then birth ordinal.
  friend bool operator<(const ParticleIdentity& a, const ParticleIdentity& b) noexcept {
    if (a.origin != b.origin) {
      if (const auto order = a.system().text().compare(b.system().text())) return order < 0;
      if (const auto order = a.stream().text().compare(b.stream().text())) return order < 0;
    }
    return a.ordinal < b.ordinal;
  }
};
// Geometry and appearance are captured once per birth-time source revision.
// DrawItem matrices here are prototype-local, never camera projections.
struct ParticlePrototype final {
  Uuid source;
  std::shared_ptr<const std::vector<DrawItem>> items;
  std::vector<std::vector<Point>> collision_pieces;
  double circle_radius{}; // document units; zero for composite prototypes
  double unit_inertia{1}; // native unit-mass polar inertia in meter squared
  std::size_t retained_bytes{};
};
struct Particle final {
  ParticleIdentity id;
  std::shared_ptr<const ParticlePrototype> prototype;
  SpatialPoint position, velocity, rest_position; // meters, artboard metric origin
  SpatialPoint acceleration{}, tick_start_velocity{}; // completed fixed-tick delta velocity / seconds
  double birth_time{}, lifetime{}, scale{1}, initial_scale{1};
  double rotation{}, angular_velocity{}; // radians, clockwise in document XY
  double mass{1}, inertia{1}, opacity{1};
  Color color{255,255,255,255};
  Color initial_color{255,255,255,255};
  double initial_opacity{1};
  Color unmapped_color{255,255,255,255};
  double unmapped_opacity{1};
  bool mapped_color{}, mapped_opacity{};
  double hue{}, saturation{}, lightness{}; // birth-time appearance effector offsets
  friend bool operator==(const Particle&, const Particle&) = default;
};
struct ParticleEmissionStream final {
  Uuid id; // emitter or graph-node-instance identity, independent of packed order
  ParticleIntent settings;
  std::vector<std::shared_ptr<const ParticleEmitterGeometry>> geometry;
  std::vector<std::shared_ptr<const ParticlePrototype>> prototypes;
  std::vector<double> weights;
  double rate_scale{1};
  bool source_identity{}; // Native multi-source recipe retains the chosen emitter identity.
  // Immutable worker-local birth effector query; does not retain live UI state.
  std::function<void(std::span<Particle>)> initialize;
};
struct ParticlePopulationView final {
  std::span<const Particle> particles;
  Point origin;
  double units_per_meter{100};
};
using ParticlePopulationResolver = std::function<std::optional<ParticlePopulationView>(const Uuid&)>;
struct ParticleTickInput final {
  Uuid owner;
  bool enabled{true};
  ParticleIntent settings;
  std::optional<RigidBodyIntent> physics;
  std::vector<ParticleEmissionStream> streams;
  std::vector<Uuid> field_particle_sources;
  std::function<void(std::span<Particle>, double, const ParticlePopulationResolver&)> apply_fields;
  std::string diagnostic;
  std::size_t retained_bytes{};
};
using ParticleTickSampler = std::function<ParticleTickInput(double, std::stop_token)>;
struct ParticleSystemDefinition final {
  Uuid owner;
  std::shared_ptr<const std::string> source_key;
  std::function<ParticleTickSampler()> make_sampler;
  std::size_t retained_bytes{};
  // Birth-time artwork can be refreshed at the original birth frame without
  // changing the motion identity or rebuilding a shared solver world.
  std::shared_ptr<const std::string> birth_appearance_key{};
  friend bool operator==(const ParticleSystemDefinition& a, const ParticleSystemDefinition& b) {
    return a.owner == b.owner &&
        (a.source_key == b.source_key || (a.source_key && b.source_key && *a.source_key == *b.source_key));
  }
};
struct ParticleFrame final {
  Uuid owner, artboard;
  Point origin;
  double units_per_meter{100}, time{};
  ParticleDimension dimension{ParticleDimension::planar};
  // Shared between tick history and publications; writes detach first.
  EvaluatedSharedVector<Particle> particles;
  std::size_t retained_bytes{};
};

// Runs body over disjoint [begin,end) ranges of [0,count), possibly concurrently.
// Each index is processed by exactly one call, so results match serial order.
using ParticleParallel = std::function<void(std::size_t count,
    const std::function<void(std::size_t begin, std::size_t end)>& body)>;
// Serial fallback, also used when no world scheduler is available.
inline void particle_serial(std::size_t count, const std::function<void(std::size_t, std::size_t)>& body) {
  if (count) body(0, count);
}
// Single lifecycle for native and Box2D particles. begin_tick expires particles,
// consumes births/ordinals and applies age size before either integrator runs.
class ParticleRuntime final {
 public:
  ParticleRuntime();
  ~ParticleRuntime();
  ParticleRuntime(ParticleRuntime&&) noexcept;
  ParticleRuntime& operator=(ParticleRuntime&&) noexcept;
  ParticleRuntime(const ParticleRuntime&) = delete;
  ParticleRuntime& operator=(const ParticleRuntime&) = delete;
  void begin_tick(const ParticleTickInput&, std::int64_t tick, double tick_rate,
                  double fps, double start_frame, std::stop_token = {},
                  const ParticleParallel& parallel = particle_serial, bool defer_fields = false);
  void integrate_native(double seconds, const ParticleParallel& parallel = particle_serial);
  void finish_tick(double seconds, const ParticleParallel& parallel = particle_serial);
  [[nodiscard]] std::span<Particle> particles();
  [[nodiscard]] std::span<const Particle> particles() const;
  [[nodiscard]] std::size_t retained_bytes(const ParticleParallel& parallel = particle_serial) const;
  void reset();
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
[[nodiscard]] double particle_random(const ParticleIdentity&, std::uint32_t seed,
                                     std::uint64_t channel) noexcept;
// Compiled particle definitions kept across document revisions. A system's
// definition (keys, sampler and its source snapshot) is reused while its
// dependency closure is unchanged and no node in it changed since it was compiled.
class ParticleDefinitionCache final {
 public:
  ParticleDefinitionCache();
  ~ParticleDefinitionCache();
  ParticleDefinitionCache(const ParticleDefinitionCache&) = delete;
  ParticleDefinitionCache& operator=(const ParticleDefinitionCache&) = delete;
  struct Impl;
  [[nodiscard]] Impl& impl() noexcept { return *impl_; }
 private:
  std::unique_ptr<Impl> impl_;
};
// `cache` (optional) reuses definitions from earlier revisions of the same document.
[[nodiscard]] std::vector<ParticleSystemDefinition> compile_particle_systems(
    const Document&, const PhysicsWorldIntent&, std::string& diagnostic,
    std::stop_token = {}, ParticleDefinitionCache* cache = nullptr);
[[nodiscard]] std::size_t particle_frame_bytes(const ParticleFrame&,
                                               const ParticleParallel& parallel = particle_serial);
}  // namespace vecto::core
