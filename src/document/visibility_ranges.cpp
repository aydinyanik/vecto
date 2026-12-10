#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"

namespace vecto::core {
Visibility visibility_at(const Document& document, const Uuid& owner, double frame) {
  if (const auto* track = document.find_composed_read_animation_track(owner, kNodeVisibility))
    if (const auto value = sample_track(*track, frame))
      if (const auto* state = std::get_if<std::int64_t>(&*value))
        return static_cast<Visibility>(*state);
  if (const auto* board = document.find_artboard(owner)) return board->visibility;
  return document.visibility_of(owner).value_or(Visibility::off);
}

bool effective_visibility_at(const Document& document, const Uuid& owner, double frame) {
  const auto* board = document.owning_artboard(owner);
  if (board && visibility_at(document, board->id, frame) == Visibility::off) return false;
  for (std::optional<Uuid> node = owner; node; node = document.parent_of(*node)) {
    const auto value = visibility_at(document, *node, frame);
    if (value != Visibility::inherit) return value == Visibility::on;
  }
  return true;
}

bool visibility_regions_editable(const Document& document, const Uuid& owner) {
  if (!animation_component_editable(document, {owner, std::string(kNodeVisibility)})) return false;
  const auto* track = document.find_composed_read_animation_track(owner, kNodeVisibility);
  return !track || (track->enabled && track->settings.before == AnimationExtrapolation::hold &&
      track->settings.after == AnimationExtrapolation::hold);
}

std::vector<VisibilityRegion> visibility_regions(const Document& document, const Uuid& owner) {
  const auto* track = document.find_composed_read_animation_track(owner, kNodeVisibility);
  std::vector<VisibilityRegion> result{{{}, {}, visibility_at(document, owner, -1e9) != Visibility::off}};
  if ((!track || (track->enabled && track->keys.empty())) && result.front().visible) {
    const auto* board = document.owning_artboard(owner);
    const auto& timeline = board ? board->timeline : document.timeline();
    const double start = timeline.playback_start, end = double(timeline.playback_end) + 1;
    return {{{}, start, false}, {start, end, true}, {end, {}, false}};
  }
  if (!track || !track->enabled || track->keys.empty()) return result;
  result.front().visible = std::get<std::int64_t>(track->keys.front().value) != static_cast<std::int64_t>(Visibility::off);
  for (const auto& key : track->keys) {
    const bool visible = std::get<std::int64_t>(key.value) != static_cast<std::int64_t>(Visibility::off);
    if (visible == result.back().visible) continue;
    result.back().end = key.frame;
    result.push_back({key.frame, {}, visible});
  }
  return result;
}

VisibilityRegion visibility_region_at(const Document& document, const Uuid& owner, double frame) {
  for (const auto& region : visibility_regions(document, owner))
    if ((!region.start || frame >= *region.start) && (!region.end || frame < *region.end)) return region;
  return {};
}
}  // namespace vecto::core
