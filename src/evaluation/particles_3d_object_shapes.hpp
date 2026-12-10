#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_object.hpp"

#include <memory>
#include <vector>

namespace vecto::core {
struct Particle3DShapeContext;

// The shapes of Object particles (particles-3d.md 8.7): every enabled, visible object nested
// directly in the appearance owner `owner` that is not a particle object and outputs 3D
// meshes, top row first. A nested object's meshes are its Solid fills (extruded or inflated
// shapes, parametric 3D primitives) and the visible mesh primitives of its glTF models, as
// evaluated at `context.frame` (`seconds` on the timeline), placed in `owner`'s frame: the
// nested object's own rotation and scale shape the copies, the owner's placement does not.
// An object whose meshes, materials and placements are unchanged keeps one record across
// evaluations. Throws when a nested branch cannot be captured.
[[nodiscard]] std::vector<std::shared_ptr<const Particle3DObject>> particle_3d_object_shapes(
    const Document& document, const GroupIntent& owner, double seconds, const Particle3DShapeContext& context);

}  // namespace vecto::core
