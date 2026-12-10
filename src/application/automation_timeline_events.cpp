#include "automation_timeline_events.hpp"
#include "vecto/core/automation_timeline.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

// GAME-031: the events of an Action over the timeline edit bridge. Each kind runs the Timeline
// command the event list runs, so undo, validation and refusals are the same.
namespace vecto::core {
namespace {
LifecycleRefusal invalid(std::string message) { return {"invalid_request", std::move(message)}; }
LifecycleRefusal range(std::string message) { return {"out_of_range", std::move(message)}; }

// Field checks that the bridge reports as out_of_range instead of a failed operation.
std::optional<LifecycleRefusal> check_fields(const AnimationEventEdit& edit) {
  if (edit.name && edit.name->empty()) return invalid("An event needs a name");
  if (edit.name && edit.name->size() > kAnimationEventName)
    return range("An event name holds at most " + std::to_string(kAnimationEventName) + " bytes");
  if (edit.text && edit.text->size() > kAnimationEventText)
    return range("An event text holds at most " + std::to_string(kAnimationEventText) + " bytes");
  if (edit.frame && !std::isfinite(*edit.frame)) return range("An event frame is a finite source frame");
  if (edit.number && (!std::isfinite(*edit.number) || std::abs(*edit.number) > 3.4028234663852886e38))
    return range("An event number is finite and fits a 32-bit float");
  return std::nullopt;
}
}  // namespace

ActionResult edit_timeline_events(EditorCore& editor, const TimelineEditRequest& request, TimelineEditReceipt& receipt) {
  const auto& document = editor.session_.document;
  auto& timeline = editor.timeline;
  if (request.kind == TimelineEditKind::event_from_markers) {
    if (!document.find_animation_clip(Uuid{request.clip})) {
      receipt.refusal = invalid("No clip has the ID " + request.clip);
      return {true, {}};
    }
    return timeline.animation_events_from_markers(Uuid{request.clip}, &receipt.events);
  }

  const Uuid source{request.clip_source};
  const auto* found = document.find_animation_source(source);
  if (!found) {
    receipt.refusal = invalid("No clip source has the ID " + request.clip_source);
    return {true, {}};
  }
  if (auto refusal = check_fields(request.event)) {
    receipt.refusal = std::move(refusal);
    return {true, {}};
  }
  if (request.kind == TimelineEditKind::event_add) {
    if (!request.event.name || !request.event.frame) {
      receipt.refusal = invalid("An event needs a name and a frame");
      return {true, {}};
    }
    AnimationEvent event;
    event.name = *request.event.name;
    event.frame = *request.event.frame;
    event.integer = request.event.integer.value_or(0);
    event.number = request.event.number.value_or(0.0);
    event.text = request.event.text.value_or(std::string{});
    Uuid created;
    auto result = timeline.add_animation_event(source, std::move(event), &created);
    if (result.ok) receipt.events = {created};
    return result;
  }

  std::vector<Uuid> events;
  for (const auto& id : request.events) {
    if (std::ranges::find(found->events, Uuid{id}, &AnimationEvent::id) == found->events.end()) {
      receipt.refusal = invalid("The Action has no event with the ID " + id);
      return {true, {}};
    }
    events.emplace_back(id);
  }
  if (events.empty()) {
    receipt.refusal = invalid("Name the event, or several in events");
    return {true, {}};
  }
  if (request.kind == TimelineEditKind::event_delete) return timeline.delete_animation_events(source, events);
  const auto& edit = request.event;
  if (!edit.name && !edit.frame && !edit.integer && !edit.number && !edit.text) {
    receipt.refusal = invalid("Name a field to change");
    return {true, {}};
  }
  return timeline.edit_animation_events(source, events, edit);
}
}  // namespace vecto::core
