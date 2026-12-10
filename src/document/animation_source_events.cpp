// GAME-031: events of an Action, stored on its animation source in source frames
// (docs/plans/game-character-runtime.md, packet GAME-031). Events are time-located records
// like keys, not properties: they are never animated (owner decision D5).
#include "vecto/core/document.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>

namespace vecto::core {

bool valid_animation_event(const AnimationEvent& event) noexcept {
  return !event.name.empty() && event.name.size() <= kAnimationEventName && std::isfinite(event.frame) &&
         std::isfinite(event.number) && std::abs(event.number) <= static_cast<double>(FLT_MAX) &&
         event.text.size() <= kAnimationEventText;
}

std::string Document::set_animation_source_events(const Uuid& id, std::vector<AnimationEvent> events) {
  const auto* found = find_animation_source(id);
  if (!found) return "That Action no longer exists.";
  if (events.size() > kAnimationSourceEvents)
    return "An Action holds at most " + std::to_string(kAnimationSourceEvents) + " events.";

  // IDs of the other sources' events, so an ID is never used twice in the document.
  std::unordered_set<Uuid> used;
  for (const auto& source : animation_sources()) {
    if (source.id == id) continue;
    for (const auto& event : source.events) used.insert(event.id);
  }
  std::unordered_set<Uuid> seen;
  for (auto& event : events) {
    if (event.name.empty()) return "An event needs a name.";
    if (event.name.size() > kAnimationEventName)
      return "An event name holds at most " + std::to_string(kAnimationEventName) + " bytes.";
    if (event.text.size() > kAnimationEventText)
      return "An event text holds at most " + std::to_string(kAnimationEventText) + " bytes.";
    if (!std::isfinite(event.frame)) return "An event needs a finite frame.";
    if (!valid_animation_event(event)) return "An event number must be finite and fit a 32-bit float.";
    if (!is_uuid_v7(event.id.text()) || used.contains(event.id) || !seen.insert(event.id).second)
      return "An event needs its own ID.";
    // A frame outside the Action's range is clamped to the nearest end.
    event.frame = std::clamp(event.frame, found->range_start, found->range_end);
  }
  std::ranges::stable_sort(events, {}, &AnimationEvent::frame);
  if (found->events == events) return {};

  std::ranges::find(mutable_animation_clip_library().sources, id, &AnimationSource::id)->events = std::move(events);
  mark_changed({}, false);
  return {};
}

}  // namespace vecto::core
