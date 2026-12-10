#include "vecto/core/document.hpp"
#include "vecto/core/solid_color.hpp"
#include <algorithm>
#include <set>
#include <unordered_map>

namespace vecto::core {
bool Document::install_motion_bake(std::vector<AnimationTrack> tracks, std::stop_token stop) {
  if (tracks.empty()) return false;
  Document candidate = *this;
  std::set<std::string> seen;
  std::vector<Uuid> owners;
  std::vector<std::pair<Uuid, std::string>> colors;  // Baked 3D color component tracks.
  for (auto& track : tracks) {
    if (stop.stop_requested()) return false;
    const auto* original = find_base_animation_track(track.id);
    if (!original || !seen.insert(track.id.text()).second || !original->enabled ||
        original->value_type != AnimationValueType::number || track.owner != original->owner ||
        track.property != original->property || track.value_type != original->value_type ||
        track.enabled != original->enabled || track.color_hue_route != original->color_hue_route ||
        !animation_component_editable(*this, {track.owner, track.property})) return false;
    std::unordered_map<std::string, const AnimationKey*> keyed;
    for (const auto& key : track.keys) {
      if (stop.stop_requested() || !keyed.emplace(key.id.text(), &key).second) return false;
    }
    // Explicit bake may replace curve settings, never the original diamonds.
    for (const auto& key : original->keys) {
      if (stop.stop_requested()) return false;
      const auto found = keyed.find(key.id.text());
      if (found == keyed.end() || found->second->frame != key.frame || found->second->value != key.value ||
          found->second->motion_connection != key.motion_connection) return false;
    }
    for (const auto& owner : animation_affected_owners(*this, track.owner))
      if (std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
    if (!rendering_color_of(track.property).empty()) colors.emplace_back(track.owner, track.property);
    auto& destination = *std::ranges::find(candidate.mutable_animation_tracks_holding(track.id), track.id,
                                           &AnimationTrack::id);
    destination = std::move(track);
  }
  if (!candidate.finite(stop) || stop.stop_requested()) return false;
  // Baked overshoot becomes authored keys; assembled 3D colors must still fit there.
  for (const auto& [owner, property] : colors)
    if (!rendering_colors_fit(candidate, owner, property)) return false;
  candidate.mark_changed(std::move(owners), false);
  *this = std::move(candidate); return true;
}
}  // namespace vecto::core
