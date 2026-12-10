#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/puppet_intent.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// One Bone of a binding's route, captured at Bind/Rebind in the binding's own
// (modifier-local) space: pivot, unit axis angle and posed length. Its influence
// animates (rig_binding.bone.<bone>.influence) and survives Rebind; Weighted
// bindings blend the Bone's motion toward rest by it, Curve Follow ignores it.
struct RigBindingBone final {
  Uuid bone;
  Point origin{};
  double angle{};   // radians
  double length{};  // posed length at bind, > 0
  // The Bone's local +Y axis in the binding space at bind: its rest width and side,
  // so a posed Scale bends Weighted and Mesh artwork as it moves the Bone's own
  // children. Zero for an unscaled, unmirrored Bone (the unit normal of `angle`).
  Point across{};
  double influence{1};  // 0..1
  friend bool operator==(const RigBindingBone&, const RigBindingBone&) = default;
};

// Curve Follow bends the artwork along one parent-to-child route's centerline.
// Weighted blends each Bone's motion by painted rest-space weights; its Bones may
// branch. Mesh bends a shape-preserving (Puppet) mesh of the artwork captured at
// Bind, each Bone holding it along its length; its Bones may branch too. The method
// is structural setup, switched by command, never keyed.
enum class RigBindingMethod : std::uint8_t { curve_follow, weighted, mesh };
inline constexpr std::array<std::string_view, 3> kRigBindingMethodNames{"curve_follow", "weighted", "mesh"};
[[nodiscard]] inline std::string_view rig_binding_method_name(RigBindingMethod method) noexcept {
  return kRigBindingMethodNames[static_cast<std::size_t>(method)];
}
[[nodiscard]] inline std::optional<RigBindingMethod> parse_rig_binding_method(std::string_view text) noexcept {
  for (std::size_t i = 0; i < kRigBindingMethodNames.size(); ++i)
    if (kRigBindingMethodNames[i] == text) return static_cast<RigBindingMethod>(i);
  return std::nullopt;
}

// A route Bone's influence channel, owned by the binding.
inline constexpr std::string_view kRigBindingBonePrefix = "rig_binding.bone.";
[[nodiscard]] inline std::string rig_binding_bone_influence_property(const Uuid& bone) {
  return std::string(kRigBindingBonePrefix).append(bone.text()).append(".influence");
}

struct RigBindingWeights;  // vecto/core/rig_binding_weights.hpp
struct RigBindingCage;     // vecto/core/rig_binding_weights.hpp

// Binding of the deformer's scope to Bones (DeformerKind::rig_binding). The
// method, Bones, bind frames and weights are structural setup; influence, each
// Bone's influence and the start/end width taper animate.
struct RigBindingIntent final {
  RigBindingMethod method{RigBindingMethod::curve_follow};
  // Curve Follow: an ordered, contiguous route. Weighted: any Bones, in weight order.
  std::vector<RigBindingBone> route;
  // Weighted only: immutable rest-space weights, shared by document copies.
  std::shared_ptr<const RigBindingWeights> weights;
  // Mesh only: the artwork's rest coverage captured at Bind/Rebind, which the mesh is
  // built from, so painting or swapping drawings never remeshes. Kept when the method
  // switches away.
  std::shared_ptr<const RigBindingCage> cage;
  double influence{1};
  double start_width{1};
  double end_width{1};
  // Weighted only: Delta Mush smooths the skinned motion through each part's rest
  // coverage, about `mush_radius` across, and restores the rest detail on top;
  // `mush_amount` (and each part's painted mush mask) blends it in. All three animate.
  bool delta_mush{false};
  double mush_amount{1};
  double mush_radius{24};
  // Mesh only, all animated: the mesh's target triangle count per part, its margin past
  // the artwork, the Rigid solver's passes, the solver engine and one sheet (Combined)
  // or one mesh per object. Kept when the method switches away.
  std::uint32_t triangles{600};
  double expansion{4};
  std::uint32_t refinement{12};
  PuppetEngine engine{PuppetEngine::rigid};
  PuppetMeshMode mesh_mode{PuppetMeshMode::combined};
  // Field-only Stiffness target (0..1): never authored or saved, the neutral base the
  // binding's Fields replace where they read.
  double stiffness{};
  // Compares weight content, not pointers.
  friend bool operator==(const RigBindingIntent&, const RigBindingIntent&);
};

inline constexpr std::size_t kMaximumRigBindingBones = 64;
// Delta Mush radius range, in the binding's units.
inline constexpr double kMinimumRigMushRadius = 1;
inline constexpr double kMaximumRigMushRadius = 4096;

// Weights, when present, must match the Bones; see valid_rig_binding_weights.
[[nodiscard]] bool valid_rig_binding(const RigBindingIntent& value) noexcept;
}  // namespace vecto::core
