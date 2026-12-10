#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/motion_bake.hpp"
#include <algorithm>

namespace vecto::core {
MotionBakeRequest MotionCommands::make_motion_bake_request(std::vector<TrackKeyRef> intervals, bool feature_aware) {
  MotionBakeRequest request;
  if (editor_.session_.transaction || editor_.session_.text_edit) { request.error = "Finish the active edit before baking"; return request; }
  end_motion_audition();
  const auto eligible = motion_key_side_targets(editor_.session_.document, editor_.timeline_.timeline_selection.keys, MotionKeySide::both);
  if (intervals.empty() || intervals.size() > kMotionBakeFrameLimit ||
      !std::ranges::all_of(intervals, [&](const auto& ref) { return std::ranges::find(eligible, ref) != eligible.end(); })) {
    request.error = "Select the motion intervals before baking"; return request;
  }
  request.source = std::make_shared<const Document>(editor_.session_.document);
  request.intervals = std::move(intervals); request.feature_aware = feature_aware;
  request.selected_keys = editor_.timeline_.timeline_selection.keys; request.selected_tracks = editor_.timeline_.timeline_selection.tracks;
  request.primary_key = editor_.timeline_.timeline_selection.primary_key; request.owners = editor_.session_.selection.ordered;
  request.artboard = editor_.session.active_artboard_id(); request.session = editor_.session.document_session_generation();
  return request;
}
ActionResult MotionCommands::commit_motion_bake(MotionBakeResult&& result) {
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before applying the bake"};
  const auto& request = result.request;
  if (result.cancelled || !result.error.empty() || !request.source || !result.candidate || result.resulting_keys.empty())
    return {false, result.error.empty() ? "Bake cancelled or incomplete" : result.error};
  if (auto refusal = selected_layer_base_write_refusal(editor_.session_.document); !refusal.empty())
    return {false, std::move(refusal)};
  if (base_rewrites_layered_channel(editor_.session_.document, *result.candidate))
    return {false, "A layer keys a channel this bake writes. Delete the layer keys or the layer before baking."};
  if (request.session != editor_.session.document_session_generation() || request.artboard != editor_.session.active_artboard_id() ||
      request.selected_keys != editor_.timeline_.timeline_selection.keys || request.selected_tracks != editor_.timeline_.timeline_selection.tracks ||
      request.primary_key != editor_.timeline_.timeline_selection.primary_key || request.owners != editor_.session_.selection.ordered ||
      editor_.session_.document.id() != request.source->id() || editor_.session_.document.mutation_revision() != request.source->mutation_revision() ||
      !(editor_.session_.document == *request.source)) return {false, "The bake context changed; prepare it again"};
  end_motion_audition();
  auto before = editor_.snapshot(); editor_.timeline_.playing = false;
  editor_.session_.document = std::move(*result.candidate); result.candidate.reset();
  // Original key identities survive. Keep canonical navigation untouched so
  // ordinary document undo/redo does not replay a generated-key selection.
  editor_.evaluate(); editor_.push_history(request.feature_aware ? "Bake Motion to Subframe Keys" : "Bake Motion to Frame Keys", std::move(before));
  return {true, "Motion baked to editable keys; Undo restores the procedural source"};
}
}  // namespace vecto::core
