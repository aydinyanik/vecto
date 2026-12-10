#pragma once
#include "vecto/core/physics_evaluation.hpp"
#include <vector>
namespace vecto::core {
struct FluidIntent;
void append_fluid_physics(const Document&,PhysicsDefinition&,std::string&,std::stop_token);
// Nested inputs of a FLIP Fluid or Granular tag: point sources, filled shapes
// and particle systems. Objects with their own physics tag are simulated
// solids, never sources; an explicit source reference replaces the collection.
struct FluidSourceNodes final { std::vector<Uuid> points, shapes, particles; };
[[nodiscard]] FluidSourceNodes fluid_source_nodes(const Document&,const FluidIntent&);
}
