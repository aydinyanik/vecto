#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/physics_fluid.hpp"
#include "fluid_data_field.hpp"
#include <span>
namespace vecto::core {
[[nodiscard]] std::shared_ptr<const EvaluatedPointSource> fluid_points(const Document&,const PhysicsFluidFrame&);
// Smoothed release progress in [0,1] since the current activation; 1 without
// shape sources. Shards bend into grains, or yield to the smooth surface.
[[nodiscard]] double fluid_release_progress(const FluidIntent&,const PhysicsFluidFrame&);
// The surface's particle weight at this frame (a surface cache input).
[[nodiscard]] double fluid_surface_weight(const FluidIntent&,const PhysicsFluidFrame&);
// The liquid surface in simulation (metric) space, before artboard placement.
[[nodiscard]] CanonicalPath fluid_metric_surface(const Document&,const FluidIntent&,const PhysicsFluidFrame&);
// Replaces the tag owner's evaluated `inputs`: source objects become the
// domain's output (shards keep their source paint), other objects stay.
// surface: a previously reconstructed fluid_metric_surface for this frame and
// these display settings, or null to reconstruct it here. data: the frame's
// Data Gradient channels; every surface, grain and shard item carries them.
[[nodiscard]] std::vector<DrawItem> fluid_draw_items(const Document&,const FluidIntent&,
    const PhysicsFluidFrame&,const Uuid& owner,const AffineTransform&,bool paint_visible,
    const CanonicalPath* surface,std::span<const DrawItem> inputs,const FluidDataGrid* data=nullptr);
}
