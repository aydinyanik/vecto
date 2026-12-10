// GAME-031: Timeline commands for the events of an Action (add, edit, delete, Events from
// Markers). Events live on the animation source in source frames and are never keyed (owner
// decision D5). Document semantics: src/document/animation_source_events.cpp.
#include "vecto/core/editor_core.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

// Every listed ID names an event of the source.
bool all_found(const AnimationSource& source, const std::vector<Uuid>& events) {
  return std::ranges::all_of(events, [&](const Uuid& id) {
    return std::ranges::find(source.events, id, &AnimationEvent::id) != source.events.end();
  });
}

// A marker's name as an event name: "Event" when unnamed, cut to the longest event name on a
// UTF-8 character boundary.
std::string event_name(const std::string& marker) {
  if (marker.empty()) return "Event";
  if (marker.size() <= kAnimationEventName) return marker;
  std::size_t size = kAnimationEventName;
  while (size > 0 && (static_cast<unsigned char>(marker[size]) & 0xC0U) == 0x80U) --size;
  return marker.substr(0, size);
}
}  // namespace

ActionResult TimelineCommands::add_animation_event(const Uuid& source, AnimationEvent event, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding an event");
  const auto* found = editor_.session_.document.find_animation_source(source);
  if (!found) return failure("That Action no longer exists");
  event.id = make_uuid_v7();
  auto events = found->events;
  events.push_back(event);
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.set_animation_source_events(source, std::move(events)); !refusal.empty())
    return failure(std::move(refusal));
  if (created) *created = event.id;
  editor_.push_history("Add Event", before);
  return success();
}

ActionResult TimelineCommands::edit_animation_events(const Uuid& source, const std::vector<Uuid>& ids,
                                                     const AnimationEventEdit& edit) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing an event");
  if (ids.empty()) return failure("Select an event first");
  const auto* found = editor_.session_.document.find_animation_source(source);
  if (!found) return failure("That Action no longer exists");
  if (!all_found(*found, ids)) return failure("That event no longer exists");
  auto events = found->events;
  for (auto& event : events) {
    if (std::ranges::find(ids, event.id) == ids.end()) continue;
    if (edit.name) event.name = *edit.name;
    if (edit.frame) event.frame = *edit.frame;
    if (edit.integer) event.integer = *edit.integer;
    if (edit.number) event.number = *edit.number;
    if (edit.text) event.text = *edit.text;
  }
  if (events == found->events) return success();
  const auto previous = found->events;
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.set_animation_source_events(source, std::move(events)); !refusal.empty())
    return failure(std::move(refusal));
  // A frame clamped back to where it was changes nothing.
  if (editor_.session_.document.find_animation_source(source)->events == previous) return success();
  editor_.push_history(ids.size() == 1 ? "Edit Event" : "Edit Events", before);
  return success();
}

ActionResult TimelineCommands::delete_animation_events(const Uuid& source, const std::vector<Uuid>& ids) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting an event");
  if (ids.empty()) return failure("Select an event first");
  const auto* found = editor_.session_.document.find_animation_source(source);
  if (!found) return failure("That Action no longer exists");
  if (!all_found(*found, ids)) return failure("That event no longer exists");
  auto events = found->events;
  std::erase_if(events, [&](const AnimationEvent& event) { return std::ranges::find(ids, event.id) != ids.end(); });
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.set_animation_source_events(source, std::move(events)); !refusal.empty())
    return failure(std::move(refusal));
  editor_.push_history(ids.size() == 1 ? "Delete Event" : "Delete Events", before);
  return success();
}

ActionResult TimelineCommands::animation_events_from_markers(const Uuid& clip_id, std::vector<Uuid>* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding events");
  const auto& document = editor_.session_.document;
  const auto* clip = document.find_animation_clip(clip_id);
  if (!clip) return failure("That clip no longer exists");
  const auto* source = document.find_animation_source(clip->source);
  if (!source) return failure("The clip's source is missing");
  // Markers are in the timeline time of the artboard whose lane shows the clip.
  const auto* artboard = document.owning_artboard(clip->root);
  if (!artboard) return failure("The clip's object is on no artboard");
  const double fps = document.timeline(artboard->id).fps;

  auto events = source->events;
  std::vector<Uuid> added;
  for (const auto& marker : artboard->markers) {
    const double frame = marker.start.seconds() * fps;
    if (!animation_clip_covers(*clip, frame)) continue;
    const double source_frame = animation_clip_source_time(*clip, frame);
    // Only markers that land inside the Action's own range become events.
    if (source_frame < source->range_start || source_frame > source->range_end) continue;
    AnimationEvent event;
    event.name = event_name(marker.name);
    event.frame = source_frame;
    const bool present = std::ranges::any_of(events, [&](const AnimationEvent& existing) {
      return existing.name == event.name && existing.frame == event.frame;
    });
    if (present) continue;
    event.id = make_uuid_v7();
    added.push_back(event.id);
    events.push_back(std::move(event));
  }
  if (added.empty()) return failure("No new marker lies inside the clip");
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.set_animation_source_events(source->id, std::move(events));
      !refusal.empty())
    return failure(std::move(refusal));
  if (created) *created = std::move(added);
  editor_.push_history("Events from Markers", before);
  return success();
}

}  // namespace vecto::core
