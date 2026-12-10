#pragma once
// API-016: key, track and clipboard edits on explicit keys/tracks (automation_timeline_edits.cpp).
namespace vecto::core {
class EditorCore;
struct TimelineEditRequest;
struct TimelineEditReceipt;
// Runs a key_* / track_* / paste edit after its precondition passed: the explicit keys, tracks or owners
// become the desktop command's context and the caller's object and key selection are restored (also in the
// recorded undo step). Sets `receipt.refusal` (and `refused`) on refusal; changes nothing then.
void edit_timeline_context(EditorCore& editor, const TimelineEditRequest& request, TimelineEditReceipt& receipt);
}  // namespace vecto::core
