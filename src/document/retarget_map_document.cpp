// Document storage of Retarget Maps (vecto/core/retarget_map.hpp), kept in the clip library
// with the clips that play through them.
#include "vecto/core/retarget_map.hpp"

#include "vecto/core/animation_clips.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>

namespace vecto::core {

const std::vector<RetargetMap>& Document::retarget_maps() const noexcept {
  static const std::vector<RetargetMap> none;
  return animation_clips_ ? animation_clips_->maps : none;
}

std::string Document::set_retarget_map(RetargetMap map) {
  if (auto problem = retarget_map_problem(*this, map); !problem.empty()) return problem;
  const auto* existing = find_retarget_map(*this, map.id);
  if (existing && (existing->source != map.source || existing->target != map.target))
    return "A map keeps the two characters it joins.";
  if (const auto* other = find_retarget_map(*this, map.source, map.target); other && other->id != map.id)
    return "These characters already have a map in this direction.";
  if (!existing && retarget_maps().size() >= kMaximumRetargetMaps) return "This document holds too many Retarget Maps.";
  std::vector<Uuid> skipped;
  for (const auto& id : map.skipped)
    if (std::ranges::find(skipped, id) == skipped.end()) skipped.push_back(id);
  map.skipped = std::move(skipped);
  if (existing && *existing == map) return {};

  const auto targets = retarget_clip_targets(*this, map);
  auto& library = mutable_animation_clip_library();
  const auto found = std::ranges::find(library.maps, map.id, &RetargetMap::id);
  if (found == library.maps.end()) library.maps.push_back(map);
  else *found = map;
  // Clips playing through it bind every object of the target character.
  std::vector<Uuid> changed;
  for (auto& clip : library.clips) {
    if (clip.retarget_map != map.id) continue;
    clip.bindings.clear();
    for (const auto& target : targets) clip.bindings.push_back({target, target});
    changed.insert(changed.end(), targets.begin(), targets.end());
  }
  mark_object_changed(std::move(changed));
  return {};
}

std::string Document::remove_retarget_map(const Uuid& id) {
  if (!find_retarget_map(*this, id)) return "That Retarget Map no longer exists.";
  const auto uses = std::ranges::count_if(animation_clips(), [&](const AnimationClip& clip) {
    return clip.retarget_map == id;
  });
  if (uses > 0)
    return uses == 1 ? std::string("A clip plays through this map. Flatten or delete it first.")
                     : std::to_string(uses) + " clips play through this map. Flatten or delete them first.";
  std::erase_if(mutable_animation_clip_library().maps, [&](const RetargetMap& map) { return map.id == id; });
  mark_object_changed({});
  return {};
}

bool Document::set_animation_clip_root_motion(const Uuid& id, std::optional<RootMotion> motion) {
  const auto* clip = find_animation_clip(id);
  if (!clip) return false;
  if (clip->root_motion == motion) return true;
  auto& library = mutable_animation_clip_library();
  auto& edited = *std::ranges::find(library.clips, id, &AnimationClip::id);
  edited.root_motion = motion;
  mark_object_changed(animation_clip_targets(edited));
  return true;
}

}  // namespace vecto::core
