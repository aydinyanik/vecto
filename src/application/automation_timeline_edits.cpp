#include "automation_timeline_edits.hpp"
#include "vecto/core/automation_timeline.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

// API-016: Dope Sheet / F-curve key commands, track commands and the Timeline clipboard over explicit
// keys and tracks (docs/slices/API-016-timeline.md). The native commands act on the Timeline key selection
// (and paste on the object selection); the explicit references become that context for one command and the
// caller's selection is restored afterwards, also in the recorded undo step.
namespace vecto::core {
namespace {
bool contains_key(const Document& document, const TrackKeyRef& ref) {
  const auto* track = document.find_container_animation_track(ref.track);
  return track && std::ranges::find(track->keys, ref.key, &AnimationKey::id) != track->keys.end();
}
// The caller's key selection without what the edit removed.
TimelineSelection surviving(const Document& document, TimelineSelection selection) {
  std::erase_if(selection.tracks, [&](const Uuid& id) { return !document.find_container_animation_track(id); });
  std::erase_if(selection.keys, [&](const TrackKeyRef& ref) { return !contains_key(document, ref); });
  if (selection.primary_key && !contains_key(document, *selection.primary_key)) selection.primary_key.reset();
  if (selection.tracks.empty()) selection.inspect_tracks = false;
  return selection;
}
std::vector<Uuid> tracks_of(const std::vector<TrackKeyRef>& keys) {
  std::vector<Uuid> tracks;
  for (const auto& key : keys) if (std::ranges::find(tracks, key.track) == tracks.end()) tracks.push_back(key.track);
  return tracks;
}
}  // namespace

void edit_timeline_context(EditorCore& editor, const TimelineEditRequest& request, TimelineEditReceipt& receipt) {
  auto& session = editor.session_;
  auto& timeline = editor.timeline_;
  const auto& document = session.document;
  const auto kind = request.kind;
  const auto refuse = [&](std::string code, std::string message) { receipt.refusal = LifecycleRefusal{std::move(code), std::move(message)}; };
  std::unordered_map<std::string_view, const AnimationTrack*> tracks;  // untrusted text is never interned
  for (const auto& track : document.container_animation_tracks()) tracks.emplace(track.id.text(), &track);
  const auto editable = [&](const AnimationTrack& track) {
    return animation_component_editable(document, {track.owner, track.property});
  };

  // Key references: {track, key} or {track, frame}.
  std::vector<TrackKeyRef> keys;
  const bool key_kind = kind >= TimelineEditKind::key_delete && kind <= TimelineEditKind::key_retime;
  const bool paste_keys = kind == TimelineEditKind::paste && !request.keys.empty();
  if (key_kind && (request.keys.empty() || request.keys.size() > kTimelineKeyRefs))
    return refuse("limit_exceeded", "Name 1 to 256 keys");
  if (request.keys.size() > kTimelineKeyRefs) return refuse("limit_exceeded", "Name at most 256 keys");
  for (const auto& ref : request.keys) {
    const auto found = tracks.find(ref.track);
    if (found == tracks.end()) { receipt.refused.push_back({ref.track, {}, "not_found"}); continue; }
    const auto& track = *found->second;
    const auto key = std::ranges::find_if(track.keys, [&](const AnimationKey& k) {
      return ref.frame ? std::abs(k.frame - *ref.frame) < kAnimationKeyFrameGap : k.id.text() == ref.key;
    });
    if (key == track.keys.end()) { receipt.refused.push_back({ref.track, ref.key, "not_found"}); continue; }
    if (!editable(track)) { receipt.refused.push_back({ref.track, std::string(key->id.text()), "not_editable"}); continue; }
    if (kind == TimelineEditKind::key_tangents && track.value_type != AnimationValueType::number) {
      receipt.refused.push_back({ref.track, std::string(key->id.text()), "not_applicable"});
      continue;
    }
    const TrackKeyRef resolved{track.id, key->id};
    if (std::ranges::find(keys, resolved) != keys.end()) return refuse("invalid_request", "A key is listed twice");
    keys.push_back(resolved);
  }
  // Track references (track edits, paste sources) and paste destinations.
  const auto resolve_tracks = [&](const std::vector<std::string>& names, std::vector<Uuid>& out) {
    for (const auto& name : names) {
      const auto found = tracks.find(name);
      if (found == tracks.end()) { receipt.refused.push_back({name, {}, "not_found"}); continue; }
      if (!editable(*found->second)) { receipt.refused.push_back({name, {}, "not_editable"}); continue; }
      if (std::ranges::find(out, found->second->id) != out.end()) { refuse("invalid_request", "A track is listed twice"); return; }
      out.push_back(found->second->id);
    }
  };
  std::vector<Uuid> track_ids, destination_tracks, destination_owners;
  const bool track_kind = kind >= TimelineEditKind::track_enable && kind <= TimelineEditKind::track_settings;
  if (track_kind && (request.tracks.empty() || request.tracks.size() > kTimelineTracks ||
                     (kind == TimelineEditKind::track_enable && request.tracks.size() != 1)))
    return refuse("limit_exceeded", kind == TimelineEditKind::track_enable ? "Name one track" : "Name 1 to 64 tracks");
  if (kind == TimelineEditKind::paste) {
    if (request.tracks.empty() == request.keys.empty()) return refuse("invalid_request", "Paste either tracks or keys");
    if (request.to_tracks.empty() == request.to_owners.empty()) return refuse("invalid_request", "Paste to either tracks or owners");
    if (request.tracks.size() > kTimelineTracks || request.to_tracks.size() > kTimelineTracks || request.to_owners.size() > kTimelineTracks)
      return refuse("limit_exceeded", "Name at most 64 tracks or owners");
    resolve_tracks(request.to_tracks, destination_tracks);
    std::unordered_map<std::string_view, Uuid> nodes;
    for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
    for (const auto& name : request.to_owners) {
      const auto found = nodes.find(name);
      if (found == nodes.end()) receipt.refused.push_back({name, {}, "not_found"});
      else if (document.effective_lock(found->second, LockScope::full_branch) || document.effective_lock(found->second, LockScope::hierarchy))
        receipt.refused.push_back({name, {}, "not_editable"});
      else if (std::ranges::find(destination_owners, found->second) != destination_owners.end())
        return refuse("invalid_request", "An owner is listed twice");
      else destination_owners.push_back(found->second);
    }
  }
  resolve_tracks(request.tracks, track_ids);
  if (receipt.refusal) return;
  if (!receipt.refused.empty()) return refuse("refused_targets", "One or more keys or tracks cannot be edited; nothing changed");
  if (kind == TimelineEditKind::key_retime && (!std::isfinite(request.pivot) || !std::isfinite(request.scale) ||
      !std::isfinite(request.offset) || request.scale <= 0))
    return refuse("out_of_range", "Retime needs a positive finite scale and finite pivot and offset");
  for (const auto value : {request.incoming, request.outgoing, request.incoming_weight, request.outgoing_weight})
    if (value && !std::isfinite(*value)) return refuse("out_of_range", "Tangents must be finite");
  const auto& edit = request.track_edit;
  if (kind == TimelineEditKind::track_settings && !edit.before && !edit.after && !edit.before_repetitions &&
      !edit.after_repetitions && !edit.start && !edit.duration && !edit.offset)
    return refuse("invalid_request", "Name at least one track attribute");
  // No-ops the native commands would record as steps.
  if ((kind == TimelineEditKind::key_move && request.frames == 0 && !request.duplicate) ||
      (kind == TimelineEditKind::track_enable && tracks.at(request.tracks.front())->enabled == request.enabled))
    return;

  // The explicit references become the command's context; the caller's selection is restored below.
  const auto caller_selection = session.selection;
  const auto caller_keys = timeline.timeline_selection;
  const auto clipboard = timeline.timeline_clipboard;
  const bool clipboard_keys = timeline.timeline_clipboard_keys;
  const auto history = session.history_revision;
  const auto context = [&](std::vector<Uuid> context_tracks, std::vector<TrackKeyRef> context_keys) {
    const auto primary = context_keys.empty() ? std::nullopt : std::optional{context_keys.back()};
    timeline.timeline_selection = {std::move(context_tracks), std::move(context_keys), primary, false, {}, {}};
  };
  context(key_kind || paste_keys ? tracks_of(keys) : track_ids, keys);
  auto& commands = editor.timeline;
  ActionResult result{true, {}};
  const auto transaction = [&](std::string label, const auto& stream) {
    result = commands.begin_key_transaction(std::move(label), keys);
    if (!result.ok) return;
    result = stream();
    if (result.ok) result = editor.session.commit_transaction();
    else (void)editor.session.cancel_transaction();
  };
  switch (kind) {
    case TimelineEditKind::key_delete: result = commands.delete_selected_keys(); break;
    case TimelineEditKind::key_move: result = commands.move_selected_keys(request.frames, request.duplicate); break;
    case TimelineEditKind::key_interpolation: result = commands.set_selected_key_interpolation(request.interpolation); break;
    case TimelineEditKind::key_tangents:
      transaction("Set Tangents", [&] {
        return commands.stream_selected_key_tangents(request.tangent_mode, request.incoming, request.outgoing,
                                                     request.incoming_weight, request.outgoing_weight);
      });
      break;
    case TimelineEditKind::key_retime:
      transaction(request.duplicate ? "Duplicate Keys" : "Retime Keys", [&] {
        return commands.stream_selected_key_retime(request.pivot, request.scale, request.offset, request.duplicate);
      });
      break;
    case TimelineEditKind::track_enable: result = commands.set_animation_track_enabled(track_ids.front(), request.enabled); break;
    case TimelineEditKind::track_delete: result = commands.delete_animation_tracks(track_ids); break;
    case TimelineEditKind::track_settings: result = commands.edit_animation_tracks(track_ids, edit); break;
    case TimelineEditKind::paste:
      result = commands.copy_timeline_animation(paste_keys);
      if (!result.ok) break;
      if (!destination_tracks.empty()) context(destination_tracks, {});
      else {
        context({}, {});
        session.selection.ordered = destination_owners;
        session.selection.primary = destination_owners.front();
        session.selection.range_anchor = session.selection.primary;
        session.selection.view_nodes.clear();
      }
      result = commands.paste_timeline_animation();
      break;
    default: result = {false, "Not a key or track edit"}; break;
  }
  const bool recorded = result.ok && session.history_revision != history;
  if (recorded && (kind == TimelineEditKind::key_move || kind == TimelineEditKind::key_retime || kind == TimelineEditKind::paste)) {
    receipt.keys = timeline.timeline_selection.keys;
    if (kind == TimelineEditKind::paste) receipt.tracks = timeline.timeline_selection.tracks;
  }
  // Restore the caller's context; the recorded step holds it on both sides.
  session.selection = caller_selection;
  timeline.timeline_selection = surviving(session.document, caller_keys);
  timeline.timeline_clipboard = clipboard;
  timeline.timeline_clipboard_keys = clipboard_keys;
  if (!result.ok) return refuse("operation_failed", result.message);
  if (recorded && !session.undo.empty()) {
    auto& entry = session.undo.back();
    entry.before.selection = caller_selection;
    entry.before.timeline_selection = caller_keys;
    entry.after.selection = session.selection;
    entry.after.timeline_selection = timeline.timeline_selection;
  }
}

}  // namespace vecto::core
