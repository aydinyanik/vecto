#pragma once
#include "puppet_plan.hpp"
#include "vecto/core/rig_binding_intent.hpp"
#include "vecto/core/rig_binding_weights.hpp"

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// The Mesh method of a Rig Binding (docs/features/painting-and-animation.md §9): the
// binding's captured cage meshed with its mesh settings (Mesh mode, Triangles, Expansion,
// Engine, Refinement) and solved by the Puppet solver, each route Bone holding the mesh
// along its rest segment by `bone_maps` (its rest-to-posed map, influence applied).
// `bone_depths` holds the sampled In Front of each Bone, ordering raster folds.
// A mesh island no Bone reaches follows its nearest Bone rigidly. `stiffness` samples
// the binding's Stiffness Fields (0..1) at rest points; empty without them. Null with
// `problem` set when nothing can be meshed. Meshes and factored systems are cached
// process-wide, so posing a binding again only back-substitutes.
[[nodiscard]] std::shared_ptr<const PuppetPlan> prepare_rig_mesh(const RigBindingIntent& binding,
                                                                 std::span<const AffineTransform> bone_maps,
                                                                 std::span<const double> bone_depths,
                                                                 const std::function<double(Point)>& stiffness,
                                                                 std::string& problem);

// The pins a Mesh binding's Bones (`bones`, at rest) place on its meshes (`meshes`, in
// paint order): Position pins at each Bone's joints and Advanced pins between them, about
// 1.5 mesh spacings apart, and one Advanced pin in the middle of every island no Bone
// reaches, following its nearest Bone. Per Object (`combined` false) a Bone belongs to the
// mesh holding most of its samples. prepare_rig_mesh poses them with pin_from each frame;
// the game exporter stores them as the binding's pin recipe.
[[nodiscard]] std::vector<PuppetPinRecipe> rig_mesh_pins(std::span<const PuppetMesh* const> meshes,
                                                         std::span<const RigBindingBone> bones, bool combined);

}  // namespace vecto::core
