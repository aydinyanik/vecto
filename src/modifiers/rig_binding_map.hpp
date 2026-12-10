#pragma once
#include "vecto/core/rig_binding.hpp"
// GAME-014: RigSpine and the Curve Follow math live in the shared solver (runtime/solver).
#include "vecto/core/rig_curve_follow.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vecto::core {

struct RigBindingWeights;
struct RigPartWeights;
struct RigMushField;
struct PuppetPlan;
struct PuppetPart;

// Evaluated, disposable plan of one binding at one frame, in modifier-local space.
struct RigBindingPlan final {
  RigBindingMethod method{RigBindingMethod::curve_follow};
  // Curve Follow: rest and posed spines, per-bone width response, rest length, start/end
  // widths and its influence (runtime/solver, rig_curve_follow.hpp).
  RigCurveFollow follow;
  // Weighted and Mesh: each Bone's rest-to-posed map; Weighted: the weights its parts sample.
  std::vector<AffineTransform> bone_maps;
  std::shared_ptr<const RigBindingWeights> weights;
  // Weighted with Delta Mush: one correction field per weights part (null where
  // the part has no lattice), blended by `mush_amount` and each part's mask.
  std::vector<std::shared_ptr<const RigMushField>> mush;
  double mush_amount{};
  // Mesh: the solved Puppet mesh of the captured cage (bone_maps hold it).
  std::shared_ptr<const PuppetPlan> mesh;
  double influence{1};
  std::uint64_t fingerprint{};
  // Weighted: the weights of the part a draw item comes from, or null.
  [[nodiscard]] const RigPartWeights* part(const Uuid& owner) const noexcept;
};

// Builds the plan for `intent` and its posed route; null with `problem` set when
// the route cannot be evaluated (the input then passes through). Mesh plans stiffen
// where `stiffness` (the binding's Stiffness Fields, 0..1) reads.
[[nodiscard]] std::shared_ptr<const RigBindingPlan> prepare_rig_binding(
    const RigBindingIntent& intent, const RigBindingRoutePose& pose, std::string& problem,
    const std::function<double(Point)>& stiffness = {});
// The hierarchy and graph entry point: poses `intent`'s route from the sampled
// document in binding space (`world_to_space`) and prepares its plan. `bound` is
// the node carrying the bound artwork; it must sit outside the route's Bones.
[[nodiscard]] std::shared_ptr<const RigBindingPlan> prepare_document_rig_binding(const Document& sampled,
    const RigBindingIntent& intent, const Uuid& bound, const AffineTransform& world_to_space, std::string& problem,
    const std::function<double(Point)>& stiffness = {});
// Weighted plans move only points of a part with weights, Mesh plans only points of
// a meshed part (`mesh_part`, from plan.mesh); others stay.
[[nodiscard]] Point map_rig_binding(Point point, const RigBindingPlan& plan, const RigPartWeights* part = nullptr,
                                    const PuppetPart* mesh_part = nullptr) noexcept;
// Mesh: the meshed part that moves `owner` (Per Object its own, Combined the one
// sheet); null for other methods or an owner without a part.
[[nodiscard]] const PuppetPart* rig_mesh_part(const RigBindingPlan& plan, const Uuid& owner) noexcept;
}  // namespace vecto::core
