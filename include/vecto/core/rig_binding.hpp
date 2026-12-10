#pragma once
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/rig_binding_intent.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct RigBindingPlan;
struct RigPartWeights;
struct PuppetPart;

// Route check: each Bone's nearest Bone ancestor is the previous route Bone (only
// ordinary Groups between them). Empty when valid; otherwise a user-facing reason.
[[nodiscard]] std::string rig_binding_route_problem(const Document&, std::span<const Uuid> route);
// Bone check for the method: Curve Follow needs a route; Weighted and Mesh need distinct Bones.
[[nodiscard]] std::string rig_binding_bones_problem(const Document&, std::span<const Uuid> bones, RigBindingMethod);

// Orders selected Bones into a binding route: one Bone that owns IK expands to
// its chain; otherwise the Bones must form one contiguous route.
[[nodiscard]] std::vector<Uuid> rig_binding_route_of(const Document&, std::span<const Uuid> bones);

// A route as evaluated on a sampled document, in a space whose inverse world
// matrix is `world_to_space`: pivots, then (Curve Follow only) the last Bone's tip.
struct RigBindingRoutePose final {
  std::vector<Point> joints;
  std::vector<Point> tips;  // per Bone
  // Per Bone: its posed joint frame in the space (Scale included, stretch excluded).
  std::vector<AffineTransform> frames;
  std::vector<double> sharpness, bias;  // per route Bone: the joint at its base
  std::vector<const BoneIntent*> bones;
  // Per Bone: its posed length factor (Stretch, with a stretching IK chain's), for the width
  // response against the one at Bind. Empty: the width responds to the stretch since Bind.
  std::vector<double> stretches;
  std::string problem;
};
[[nodiscard]] RigBindingRoutePose pose_rig_binding_route(
    const Document& sampled, std::span<const Uuid> route, AffineTransform world_to_space,
    RigBindingMethod method = RigBindingMethod::curve_follow);

// Enabled Rig Bindings that deform `node`: its own and its ancestors' binding
// children, innermost (applied first) first.
[[nodiscard]] std::vector<Uuid> rig_bindings_over(const Document&, const Uuid& node);

// Undoes those bindings for a displayed world point (outermost first), giving the
// world point the artwork has at rest; empty where the pose cannot be inverted
// unambiguously (a crease, or a point no rest point reaches).
[[nodiscard]] std::optional<Point> rig_binding_rest_point(const Document& sampled, const Uuid& node, Point world);

// The bindings over `node` at the sampled pose, prepared once: maps points of the
// node's own space at rest to where the bindings show them (innermost first). An
// unevaluable binding passes points through, as in the evaluator.
class RigBindingPose final {
 public:
  RigBindingPose(const Document& sampled, const Uuid& node);
  // Nothing deforms the node.
  [[nodiscard]] bool empty() const noexcept { return steps_.empty(); }
  [[nodiscard]] Point map(Point local) const noexcept;
  // The map's linearization at `local`, in the node's space: the posed point and how
  // the artwork turns and stretches there.
  [[nodiscard]] AffineTransform linear_at(Point local) const noexcept;

 private:
  struct Step final {
    AffineTransform to_space, from_space;
    std::shared_ptr<const RigBindingPlan> plan;
    const RigPartWeights* part{};
    const PuppetPart* mesh_part{};
  };
  AffineTransform to_world_, from_world_;
  std::vector<Step> steps_;
  double step_{1e-3};  // node units for the numeric derivative
};

// Bind/Rebind: records the route's current pose in the binding's space.
[[nodiscard]] std::vector<RigBindingBone> capture_rig_binding(const RigBindingRoutePose&, std::span<const Uuid> route,
                                                              RigBindingMethod method = RigBindingMethod::curve_follow);
}  // namespace vecto::core
