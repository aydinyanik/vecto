#pragma once
#include "vecto/core/document.hpp"

#include <functional>
#include <memory>
#include <stop_token>

namespace vecto::core {
struct ConstraintTag;
// Bake Transforms (docs/features/constraints.md section 5): samples constrained
// poses per frame and writes them as Direct keys, then disables the baked tags. An
// IK Chain keys its bones' rotation and stretch; other constrained owners key their
// own position, rotation and scale. Keys are reduced to Linear keys within a tolerance.
inline constexpr double kRigBakeRotationTolerance = 0.01;  // degrees
inline constexpr double kRigBakeStretchTolerance = 1e-4;  // also scale
inline constexpr double kRigBakePositionTolerance = 0.01;
inline constexpr std::int32_t kRigBakeFrameLimit = 100000;

struct RigBakeOptions final {
  std::int32_t first{}, last{};
};
struct RigBakePreview final {
  std::vector<Uuid> tags;  // constraint tags to bake
  std::string error;
};
struct RigBakeResult final {
  std::shared_ptr<const Document> source;
  std::optional<Document> candidate;
  std::size_t samples{}, keys{};
  std::string error;
  bool cancelled{};
};
// Enabled tags that are selected, else owned by the selection (or, for IK Chains,
// ending at or targeting it), else every enabled tag. An owner's Transform and
// Parent tags bake together; a Bone's IK Chain bakes apart from its other tags.
[[nodiscard]] RigBakePreview preview_rig_bake(const Document&, const std::vector<Uuid>& selection, const RigBakeOptions&);
// Read-only and thread-safe on the immutable source; progress receives done/total frames.
[[nodiscard]] RigBakeResult prepare_rig_bake(std::shared_ptr<const Document>, const std::vector<Uuid>& tags,
    const RigBakeOptions&, std::stop_token = {}, const std::function<void(std::size_t, std::size_t)>& progress = {});
// True when the tag never applies: disabled without an Enabled track, or at zero
// Strength without a Strength track (a baked or Direct-only constraint).
[[nodiscard]] bool constraint_tag_direct(const Document&, const Uuid& owner, const ConstraintTag&);
// Bake Deformation to Paths (painting-and-animation.md, Stage 5c-3): each path,
// rectangle or primitive deformed by a Rig Binding is fitted over the range with
// the coherent schedule shared with Lottie export (fixed anchors, Linear
// path-point keys within kRigPathBakeTolerance document units). An editable copy
// is added right after the bound object, which is hidden; the rig stays intact.
inline constexpr double kRigPathBakeTolerance = 0.125;
struct RigPathBakePreview final {
  std::vector<Uuid> bindings;  // Rig Bindings to bake
  std::size_t paths{};         // bound paths, rectangles and primitives
  std::string error;
};
// Selected Rig Bindings, else the bindings directly under selected artwork.
[[nodiscard]] RigPathBakePreview preview_rig_path_bake(const Document&, const std::vector<Uuid>& selection, const RigBakeOptions&);
// Read-only and thread-safe on the immutable source; progress receives done/total paths.
[[nodiscard]] RigBakeResult prepare_rig_path_bake(std::shared_ptr<const Document>, const std::vector<Uuid>& bindings,
    const RigBakeOptions&, std::stop_token = {}, const std::function<void(std::size_t, std::size_t)>& progress = {});
// Indices of the samples kept so that linear interpolation between them stays
// within `tolerance` of every sample (endpoints always kept).
[[nodiscard]] std::vector<std::size_t> reduce_linear_keys(const std::vector<double>& samples, double tolerance);
}  // namespace vecto::core
