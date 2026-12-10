#pragma once
#include "vecto/core/particle_evaluation.hpp"
#include "vecto/core/canonical_path.hpp"

namespace vecto::core {
struct ParticlePathPlane final {
  std::shared_ptr<const CanonicalPath> path;
  SpatialMatrix to_metric; // local document geometry -> artboard meters
  bool filled_region{true}; // Canonical topology contract, independent of paint.
};
struct ParticleBirthSite final {
  SpatialPoint position, tangent, normal, plane_normal, source_direction;
};
struct ParticleEmitterGeometry final {
  struct Plane final {
    SpatialPoint origin, x_axis, y_axis, normal, custom_direction;
    geometry::ArcLengthTable arcs;
    std::vector<std::array<Point,3>> triangles;
    std::vector<double> triangle_areas;
    std::vector<std::vector<Point>> fill;
    double length{}, area{};
  };
  Uuid source;
  std::vector<Plane> planes;
  double length{}, area{};
  std::size_t retained_bytes{};
};
[[nodiscard]] std::shared_ptr<const ParticleEmitterGeometry> prepare_particle_emitter(
    const Uuid&, std::span<const ParticlePathPlane>, const ParticleIntent&, std::stop_token = {});
[[nodiscard]] std::optional<ParticleBirthSite> particle_birth_site(
    const ParticleEmitterGeometry&, const ParticleIntent&, double along, double across, double side);
} // namespace vecto::core
