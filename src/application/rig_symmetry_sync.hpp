#pragma once
// Live rig symmetry's paired authoring (rigging Stage 11d; rig_symmetry.hpp).
#include "vecto/core/animation.hpp"
#include "vecto/core/bone_intent.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_symmetry.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;
struct RigBindingWeights;

// What each paired node had at the last sync: only the paired state, so holding it
// never shares (and later forces a copy of) the document's storage.
struct RigSymmetryRecord final {
  std::optional<TransformIntent> transform;
  std::optional<BoneIntent> bone;
  std::optional<ObjectConstraints> constraints;
  std::optional<std::vector<PathContourIntent>> contours;
  bool binding{};
  std::shared_ptr<const RigBindingWeights> weights;
  std::vector<AnimationTrack> tracks;  // transform, Bone and constraint tag channels
  [[nodiscard]] const AnimationTrack* track(std::string_view property) const noexcept;
};
struct RigSymmetryBaseline final {
  std::vector<RigSymmetryPair> pairs;
  std::unordered_map<Uuid, RigSymmetryRecord> records;
};
[[nodiscard]] RigSymmetryBaseline record_rig_symmetry(const Document&);

struct RigSymmetrySync final {
  bool changed{};      // a partner was written
  bool paused_path{};  // a paired path's topology differs, so its points did not mirror
};

// Mirrors onto each pair's partner what one side changed since `baseline`: Bone
// settings, constraint tag settings, their keys, painted weights and path points
// always; transforms and their keys only with `transforms`. A pair edited on both
// sides keeps both edits; pairs made since the baseline wait for the next one.
// `baseline` becomes the document's state after the sync.
RigSymmetrySync sync_rig_symmetry(Document& document, RigSymmetryBaseline& baseline, bool transforms);

// The reflection pairing `a` with `b` in `shown`'s placement: across the world-vertical
// line midway between their pivots, in a shared parent's space; or across the parent's
// X axis when their parents are a pair (`paired`). Empty when neither applies.
[[nodiscard]] std::optional<RigReflection> rig_pair_reflection(
    const Document& shown, const Uuid& a, const Uuid& b, const std::function<bool(const Uuid&, const Uuid&)>& paired);

// Make Symmetric: writes `source`'s transform, Bone and constraint tag settings onto
// its partner, mirrored. True when the partner changed.
bool mirror_rig_pair(Document& document, const RigSymmetryPair& pair, const Uuid& source);

}  // namespace vecto::core
