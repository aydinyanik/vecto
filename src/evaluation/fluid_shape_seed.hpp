#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/physics_fluid.hpp"
#include <span>
#include <stop_token>
#include <vector>

namespace vecto::core {
// The domain's seed lattice: half-cell spacing over the whole tank, metric y up.
struct FluidSeedLattice final {
  int columns{}, rows{};
  double spacing{};
  std::uint64_t interval{};
  Point velocity{};
};
// A filled shape source in metric y-up space: closed fill contours with
// nonzero winding (holes reversed), and its stroked outline polylines.
struct FluidShapeSource final {
  Uuid id;
  std::vector<std::vector<Point>> fill;
  std::vector<std::vector<Point>> outline;
};
// Flattens a path within `tolerance` after `transform`. Fill contours are
// closed implicitly; outline contours stay open unless the path closes them.
[[nodiscard]] std::vector<std::vector<Point>> flatten_fluid_contours(
    const CanonicalPath&, const AffineTransform&, double tolerance, bool outline);
// One particle per lattice site whose jittered Voronoi cell meets a source
// fill. Its area and shard are exactly the fill inside that cell, so the
// shards tile each source with no gap or overlap and conserve its area.
// Claimed sites are marked in `occupied`; point seeds fill only the rest.
void seed_fluid_shapes(std::span<const FluidShapeSource>, const FluidSeedLattice&,
                       std::vector<unsigned char>& occupied, std::vector<PhysicsFluidParticle>& particles,
                       PhysicsFluidShards& shards, std::stop_token = {});
} // namespace vecto::core
