// Landmark constraint (motion-tracking.md 6.2; TRACK-003 T3b).
#include "landmark_constraint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/spatial.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {

std::optional<ScenePoint> landmark_constraint_point(const Document& doc, const ConstraintTag& tag, ConstraintTagState& state, std::string& problem,
                                                    std::string& note) {
  ScenePoint sum{};
  double weight{};
  std::size_t lost{};
  std::unordered_map<Uuid, SceneFrame> frames;  // per tracker, once per tag
  for (const auto& target : tag.targets) {
    auto& shown = state.targets.emplace_back();
    shown.target = target.id;
    if (target.object.empty() || !target.track) continue;
    const auto* tracker = doc.motion_tracking.find(target.object);
    if (!tracker) { shown.note = "Pick a track of a Motion Tracker"; if (problem.empty()) problem = shown.note; continue; }
    if (!tracker->points.find(target.track->track)) {
      shown.note = "Track deleted: pick another track";
      if (problem.empty()) problem = shown.note;
      continue;
    }
    const auto* solve = tracker->solve.get();
    if (const auto reason = scene_unusable_reason(solve, false); !reason.empty()) { shown.note = reason; ++lost; continue; }
    auto found = frames.find(target.object);
    if (found == frames.end()) found = frames.emplace(target.object, camera_scene_frame(*solve, tracker->scene)).first;
    const auto point = scene_landmark(*solve, found->second, target.track->track, tag.settings.landmark_distance);
    if (!point) {
      shown.note = std::string(tracker->points.find(target.track->track)->name) + " is not a landmark of the camera solve";
      ++lost;
      continue;
    }
    shown.valid = true;
    shown.pivot = {(*point)[0], (*point)[1]};
    if (target.weight <= 0) continue;
    for (std::size_t i = 0; i < 3; ++i) sum[i] += target.weight * (*point)[i];
    weight += target.weight;
  }
  if (!problem.empty()) return std::nullopt;
  if (std::ranges::all_of(tag.targets, [](const ConstraintTarget& target) { return target.object.empty() || !target.track; })) {
    problem = "Pick a track";
    return std::nullopt;
  }
  if (!(weight > 0)) {
    if (lost) {
      note = state.targets.empty() ? std::string{} : state.targets.front().note;
      for (const auto& shown : state.targets) if (shown.note != note) { note = "No landmark of the targets is solved"; break; }
    }
    return std::nullopt;
  }
  for (auto& value : sum) value /= weight;
  return sum;
}

std::optional<ScenePoint> landmark_input_delta(const Document& doc, const Uuid& owner, const ScenePoint& point, double strength,
                                               std::string& problem) {
  const auto* transform = doc.transform_of(owner);
  if (!transform || !transform->spatial.enabled) {
    problem = "Turn on 3D for this object: a Landmark places it in the solved scene";
    return std::nullopt;
  }
  const auto world = spatial_world(doc, owner);
  if (!world) { problem = "The object has no 3-D placement"; return std::nullopt; }
  const auto pivot = world->map({transform->origin.x, transform->origin.y, transform->spatial.origin_z});
  // The parent's linear part (the artboard's space for a top-level node).
  SpatialMatrix parent;
  if (const auto above = doc.parent_of(owner); above && !doc.find_artboard(*above)) {
    const auto placed = spatial_world(doc, *above);
    if (!placed) { problem = "The parent has no 3-D placement"; return std::nullopt; }
    parent = *placed;
  }
  for (const std::size_t i : {3u, 7u, 11u}) parent.m[i] = 0;
  const auto inverse_parent = inverse(parent);
  if (!inverse_parent) { problem = "The parent transform is singular"; return std::nullopt; }
  const SpatialPoint delta{strength * (point[0] - pivot.x), strength * (point[1] - pivot.y), strength * (point[2] - pivot.z)};
  const auto local = inverse_parent->map(delta);
  if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z)) { problem = "The landmark is out of range"; return std::nullopt; }
  return ScenePoint{local.x, local.y, local.z};
}
} // namespace vecto::core
