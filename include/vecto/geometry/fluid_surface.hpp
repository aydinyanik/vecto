#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/physics_fluid.hpp"
#include <span>
namespace vecto::geometry {
// `weight` scales every particle's contribution; below one the surface grows
// out of the densest regions, for a gradual shape-to-surface release.
[[nodiscard]] core::CanonicalPath fluid_surface(std::span<const core::PhysicsFluidParticle>,
    core::Point tank,double smoothing,double tolerance,std::span<const core::PhysicsFluidSolid> solids={},double weight=1);
// Sand surface: the morphological closing of the grain discs (radius
// grain_scale * sqrt(area / pi)) by smoothing * one mean grain diameter. A lone
// grain is its own disc; pores and gaps narrower than the closing diameter,
// which the grid cannot resolve, fill; wider gaps keep clumps apart.
// `weight` scales the grain radii for the release.
[[nodiscard]] core::CanonicalPath granular_surface(std::span<const core::PhysicsFluidParticle>,
    core::Point tank,double grain_scale,double smoothing,double tolerance,
    std::span<const core::PhysicsFluidSolid> solids={},double weight=1);
}
