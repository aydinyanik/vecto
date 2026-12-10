// Pose changes moved to the other side of a rig (rig_pose_capture.hpp; Stage 11a).
#include "rig_pose_capture.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/rig_mirror.hpp"

#include <algorithm>
#include <unordered_map>

namespace vecto::core {
namespace {

// The world-vertical reflection in `object`'s parent space; children of a sided parent
// (a left or right chain) reflect across the chain's own X axis.
RigReflection side_reflection(const Document& shown, const Uuid& object) {
  const auto parent = shown.parent_of(object);
  if (parent && shown.find_group(*parent) && has_side_name(shown.name_of(*parent))) return kRigChildReflection;
  std::optional<AffineTransform> world;
  if (parent && shown.find_group(*parent)) world = shown.world_matrix(*parent);
  else if (const auto* board = shown.owning_artboard(object)) world = affine_from(board->transform);
  const auto reflection = world ? parent_reflection(*world, {}) : std::nullopt;
  return reflection ? *reflection : RigReflection{{}, 90};
}

}  // namespace

std::vector<RigPoseChange> mirror_rig_pose_changes(const Document& shown, const std::vector<Uuid>& scope,
                                                   const std::vector<RigPoseChange>& changes) {
  std::unordered_map<std::string, std::vector<Uuid>> named;
  for (const auto& id : scope) named[std::string(shown.name_of(id))].push_back(id);
  const auto partner = [&](const Uuid& id) {
    const auto name = std::string(shown.name_of(id));
    const auto other = mirrored_side_name(name);
    const auto found = named.find(other);
    return other != name && found != named.end() && found->second.size() == 1 ? found->second.front() : id;
  };
  std::vector<RigPoseChange> result;
  for (const auto& change : changes) {
    const auto target = partner(change.owner);
    auto moved = change.change;
    if (change.property == kTransformPositionX || change.property == kTransformPositionY) {
      const auto other = change.property == kTransformPositionX ? kTransformPositionY : kTransformPositionX;
      const auto paired = std::ranges::find_if(changes, [&](const RigPoseChange& entry) {
        return entry.owner == change.owner && entry.property == other;
      });
      const auto reflection = side_reflection(shown, target);
      moved = mirror_pose_delta(change.property, change.change, paired != changes.end() ? paired->change : AnimationValue{0.0},
                                reflection);
      // A sparse pose stores one component; its reflection can move the other one too.
      if (paired == changes.end())
        result.push_back({target, std::string(other), mirror_pose_delta(other, AnimationValue{0.0}, change.change, reflection),
                          false});
    } else if (change.property == kTransformRotation) {
      moved = mirror_pose_delta(change.property, change.change, 0.0, side_reflection(shown, target));
    } else if (change.property == kDrawingShow && target != change.owner) {
      // The partner layer's drawing with the same (or mirrored) name.
      const auto& drawing = std::get<std::string>(change.change);
      const auto name = drawing.empty() ? std::string{} : std::string(shown.name_of(Uuid{drawing}));
      const auto* children = shown.children_of(target);
      const auto same = children ? std::ranges::find_if(*children, [&](const Uuid& child) {
        const auto child_name = std::string(shown.name_of(child));
        return child_name == name || child_name == mirrored_side_name(name);
      }) : std::vector<Uuid>::const_iterator{};
      if (drawing.empty()) moved = std::string{};
      else if (children && same != children->end()) moved = same->text();
      else continue;
    }
    result.push_back({target, change.property, std::move(moved), change.additive});
  }
  return result;
}

}  // namespace vecto::core
