#pragma once
// GAME-031: event_add, event_edit, event_delete and event_from_markers of the timeline edit bridge
// (automation_timeline_events.cpp), through the same Timeline commands as the event list.
#include "vecto/core/action_result.hpp"

namespace vecto::core {
class EditorCore;
struct TimelineEditRequest;
struct TimelineEditReceipt;
// Runs an event edit after its precondition passed. Sets `receipt.refusal` for a request naming
// nothing that exists or carrying invalid fields (nothing changes then); otherwise returns the
// command's result and fills `receipt.events` with the created events.
ActionResult edit_timeline_events(EditorCore& editor, const TimelineEditRequest& request, TimelineEditReceipt& receipt);
}  // namespace vecto::core
