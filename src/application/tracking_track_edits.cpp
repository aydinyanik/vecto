#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "tracking_job.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::core {
namespace {
const std::vector<Uuid> no_tracks;
std::unordered_map<Uuid, std::size_t> record_indices(const TrackRecords& records) {
  std::unordered_map<Uuid, std::size_t> indices;
  indices.reserve(records.size());
  std::size_t i{};
  for (const auto& point : records) indices.emplace(point.id, i++);
  return indices;
}
} // namespace
void TrackingCommands::prune_selection() const {
  const auto& document = editor_.session_.document;
  const std::array<std::uint64_t, 3> state{editor_.session.document_session_generation(),
      editor_.session.document_restore_generation(), document.mutation_revision()};
  if (state == pruned_state_ && document.id() == pruned_document_) return;
  // Selection belongs to one document session: another open or a new document starts empty, even
  // when it holds the same tracker and track IDs (the same file again, a copy). Undo/redo keep it.
  const bool other_session = state[0] != pruned_state_[0] || document.id() != pruned_document_;
  pruned_state_ = state; pruned_document_ = document.id();
  bool changed{};
  if (other_session) {
    changed = std::ranges::any_of(selection_, [](const auto& entry) { return !entry.second.empty(); });
    selection_.clear();
  }
  std::vector<std::uint32_t> live;
  for (auto at = selection_.begin(); at != selection_.end();) {
    const auto* tracker = document.motion_tracking.find(at->first);
    if (!tracker) { changed = changed || !at->second.empty(); at = selection_.erase(at); continue; }
    if (auto& ids = at->second; !ids.empty()) {
      live.clear(); live.reserve(tracker->points.size());
      for (const auto& point : tracker->points) live.push_back(point.id.handle());
      std::ranges::sort(live);
      changed = std::erase_if(ids, [&](Uuid id) { return !std::ranges::binary_search(live, id.handle()); }) || changed;
    }
    ++at;
  }
  if (changed) ++selection_revision_;
}
std::uint64_t TrackingCommands::selection_revision() const { prune_selection(); return selection_revision_; }
const std::vector<Uuid>& TrackingCommands::selected_tracks(Uuid tracker) const {
  prune_selection();
  const auto at = selection_.find(tracker);
  return at == selection_.end() ? no_tracks : at->second;
}
bool TrackingCommands::track_selected(Uuid tracker, Uuid track) const {
  prune_selection();  // cheap when nothing changed; another session's selection never shows here
  const auto at = selection_.find(tracker);
  return at != selection_.end() && std::ranges::binary_search(at->second, track.handle(), {}, &Uuid::handle);
}
void TrackingCommands::select_tracks(Uuid tracker, std::vector<Uuid> tracks) {
  prune_selection();  // the selection is made in the current session (prune_selection clears it in another)
  std::ranges::sort(tracks, {}, &Uuid::handle);
  tracks.erase(std::unique(tracks.begin(), tracks.end()), tracks.end());
  auto& selected = selection_[tracker];
  if (selected == tracks) return;
  selected = std::move(tracks); ++selection_revision_;
}
std::vector<Uuid> TrackingCommands::run_tracks(Uuid tracker_id, std::size_t* locked, bool any_frame, std::optional<double> at) const {
  std::vector<Uuid> result;
  if (locked) *locked = 0;
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return result;
  // Enabled at the playhead (one scan finds the animated tracks; the rest read their base).
  const auto animated = tracking_enabled_animation(document, tracker_id);
  const double frame = at ? *at : editor_.timeline_.current_frame;
  const auto collect = [&](bool selected_only) {
    for (const auto& point : tracker->points) {
      if (selected_only && !track_selected(tracker_id, point.id)) continue;
      if (!any_frame && !tracking_enabled_at(animated, point, frame)) continue;
      if (point.locked) { if (locked) ++*locked; continue; }
      result.push_back(point.id);
    }
  };
  collect(true);
  if (result.empty() && selected_tracks(tracker_id).empty()) collect(false);
  return result;
}
ActionResult TrackingCommands::correct(Uuid tracker, const std::vector<std::pair<Uuid, Point>>& positions) {
  const auto footage = editor_.session_.document.motion_tracking.footage(tracker);
  const auto displayed = displayed_source_plate(editor_.frame.scene(), footage);
  if (!displayed) return {false, "No displayed source frame available"};
  return correct(tracker, positions, *displayed);
}
ActionResult TrackingCommands::correct(Uuid tracker_id, const std::vector<std::pair<Uuid, Point>>& positions, const SourcePlate& displayed) {
  // A surface moves as a whole: its corners shown on this frame follow the new position.
  std::vector<KeyEdit> edits;
  edits.reserve(positions.size());
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  std::size_t hidden{}; // surfaces with no corners on this frame (neither a key nor a sample)
  for (const auto& [id, position] : positions) {
    const auto* point = tracker ? tracker->points.find(id) : nullptr;
    if (!point || !point->is_surface()) { edits.push_back({id, position, {}}); continue; }
    const auto shown = shown_surface(*tracker, *point, displayed.frame);
    if (!shown) { ++hidden; continue; }
    const auto centre = surface_centre(*shown, tracker->lens);
    edits.push_back({id, position, translated_surface(*shown, {position.x - centre.x, position.y - centre.y})});
  }
  return commit_keys(tracker_id, edits, displayed, hidden);
}
std::optional<SurfaceQuad> TrackingCommands::shown_surface(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    const SourceFrameId& frame) const {
  if (const auto key = std::ranges::find(point.anchors, frame, &TrackingAnchor::frame); key != point.anchors.end()) return key->corners;
  SurfaceQuad corners{};
  const auto sample = tracking_marker_sample(tracker, point, frame.seconds(), &corners);
  if (sample && sample->frame == frame) return corners;
  return std::nullopt;
}
ActionResult TrackingCommands::commit_keys(Uuid tracker_id, const std::vector<KeyEdit>& edits, const SourcePlate& displayed,
    std::size_t hidden) {
  if (job_) return {false, "Stop the current analysis before correcting a track"};
  const auto hidden_text = hidden == 1 ? std::string("1 surface skipped: it shows no corners on this frame") :
      std::to_string(hidden) + " surfaces skipped: they show no corners on this frame";
  if (edits.empty()) {
    if (!hidden) return {false, "Select a track to correct"};
    status(hidden_text);
    return {false, hidden_text};
  }
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  const auto* image = current ? document.raster.find_image(document.motion_tracking.footage(tracker_id)) : nullptr;
  if (!current || !image || !image->video_source || !image->video) return {false, "Footage is unavailable"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (tracking_source_identity(*image, displayed) != current->source) return {false, "Different footage — restore this tracker's original video"};
  // A track whose new position would leave the usable footage keeps its position (a surface: a
  // quad that is no longer convex or lies too far off the frame); the other tracks of a
  // multi-track drag are still corrected.
  const auto usable = [&](const KeyEdit& edit) {
    const auto* point = current->points.find(edit.track);
    return point && point->is_surface() ? surface_quad_usable(edit.corners, displayed.domain.width, displayed.domain.height, current->lens) :
        tracking_position_usable(edit.position, displayed.domain);
  };
  const auto is_surface = [&](const KeyEdit& edit) { const auto* point = current->points.find(edit.track); return point && point->is_surface(); };
  std::size_t skipped{}, skipped_surfaces{};
  for (const auto& edit : edits) if (!usable(edit)) { ++skipped; skipped_surfaces += is_surface(edit); }
  if (skipped == edits.size() && !hidden)
    return {false, skipped_surfaces == skipped ? "Keep the surface corners convex, in clockwise order and near the footage" :
        "Choose a feature inside the footage, away from its edge"};
  auto tracker = *current;
  const auto indices = record_indices(tracker.points);
  const auto& frame = displayed.frame;
  // The key's sample on a frame the tracker's table holds (frames outside every tracked range
  // carry only the key until a run reaches them).
  const auto table_frame = tracker.frames ? tracker.frames->locate(frame) : std::nullopt;
  const auto key_frame = table_frame ? tracker.frames->frame(*table_frame) : std::nullopt;
  bool changed{};
  std::size_t locked{}, excluded{};
  // A key on a frame where Enabled is off would be a sample no consumer may use: refused.
  const auto enabled = exclusion(tracker_id);
  for (const auto& edit : edits) {
    if (!usable(edit)) continue;
    const auto id = edit.track;
    const auto at = indices.find(id);
    if (at == indices.end()) continue;
    if (tracker.points[at->second].locked) { ++locked; continue; }
    if (tracking_excluded(tracker.points[at->second], enabled->times(id), frame)) { ++excluded; continue; }
    const auto& stored = tracker.points[at->second];
    const bool surface = stored.is_surface();
    const auto position = surface ? surface_centre(edit.corners, tracker.lens) : edit.position;
    const auto corners = surface ? edit.corners : std::array<Point, 4>{};
    const auto anchor = std::ranges::lower_bound(stored.anchors, frame.seconds(), {}, [](const auto& a) { return a.frame.seconds(); });
    if (anchor != stored.anchors.end() && anchor->frame == frame && anchor->position == position && anchor->corners == corners) continue;
    auto& point = tracker.points.write(at->second);
    // A key: its authored position (a surface: its corners) and stamp. Every other sample stays
    // valid; those tracked before it on its path now read as older than key until a run re-produces them.
    const auto stamp = ++point.input_revision;
    const auto key = point.anchors.begin() + (anchor - stored.anchors.begin());
    if (key != point.anchors.end() && key->frame == frame) { key->position = position; key->stamp = stamp; key->corners = corners; }
    else point.anchors.insert(key, {frame, position, stamp, corners});
    if (key_frame) {
      std::vector<TrackCorners> quads;
      auto samples = point.samples ? tracking_observations(tracker, point, surface ? &quads : nullptr) : std::vector<TrackObservation>{};
      const auto own = std::ranges::lower_bound(samples, key_frame->pts, {}, [](const TrackObservation& o) { return o.frame.pts; });
      const auto index = static_cast<std::size_t>(own - samples.begin());
      const bool existing = own != samples.end() && own->frame.pts == key_frame->pts;
      const TrackObservation sample{*key_frame, position, 1, 0, true, existing && own->backward, false};
      if (existing) *own = sample; else samples.insert(own, sample);
      if (surface) { if (existing) quads[index] = corners; else quads.insert(quads.begin() + std::ptrdiff_t(index), corners); }
      point.samples = finish_tracking_samples(pack_tracking_samples(*tracker.frames, samples, quads));
      add_tracking_provenance(point.provenance, {key_frame->pts, key_frame->end_pts, point.pattern, point.search, key_frame->pts, false,
          stamp, point.key_smooth});
    }
    changed = true;
  }
  const auto skipped_points = skipped - skipped_surfaces;
  std::string notes = skipped_points ? std::to_string(skipped_points) + (skipped_points == 1 ? " track stays" : " tracks stay") +
      " where it was: its new position is too close to the footage edge" : std::string{};
  if (skipped_surfaces)
    notes += (notes.empty() ? "" : " · ") + std::to_string(skipped_surfaces) + (skipped_surfaces == 1 ? " surface stays" : " surfaces stay") +
        " where it was: its corners would not stay convex, clockwise and near the footage";
  if (hidden) notes += (notes.empty() ? "" : " · ") + hidden_text;
  if (locked) notes += (notes.empty() ? "" : " · ") + tracking_locked_text(locked);
  if (excluded) notes += (notes.empty() ? "" : " · ") + (excluded == 1 ? std::string("1 track is disabled on this frame — turn its Enabled on to key it") :
      std::to_string(excluded) + " tracks are disabled on this frame — turn their Enabled on to key them");
  if (!changed) {
    if (!notes.empty()) status(notes);
    return {locked == 0 && excluded == 0 && hidden == 0 && skipped != edits.size(), notes};
  }
  const bool surfaces = std::ranges::all_of(edits, [&](const KeyEdit& edit) {
    const auto* point = current->points.find(edit.track); return point && point->is_surface(); });
  const auto label = surfaces ? (edits.size() == 1 ? "Key Surface" : "Key Surfaces") :
      (edits.size() == 1 ? "Correct Tracking Point" : "Correct Tracking Points");
  const auto result = editor_.structural_action(label, [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) {
    *progress_ = {}; progress_->tracker = tracker_id; progress_->footage = document.motion_tracking.footage(tracker_id);
    if (!notes.empty()) status("Corrected " + std::to_string(edits.size() - skipped - locked - excluded) + " of " + std::to_string(edits.size() + hidden) + " tracks · " + notes);
  }
  return result;
}
ActionResult TrackingCommands::set_enabled(Uuid tracker_id, const std::vector<Uuid>& tracks, bool enabled) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before changing which tracks are analysed"};
  std::vector<ChannelEdit> edits;
  edits.reserve(tracks.size());
  for (const auto id : tracks) edits.push_back({id, TrackingChannel::enabled, enabled ? 1. : 0.});
  return edit_channels(tracker_id, edits, enabled ? "Enable Tracks" : "Disable Tracks");
}
ActionResult TrackingCommands::key_enabled(Uuid tracker_id, const std::vector<Uuid>& tracks) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before changing which tracks are analysed"};
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  std::vector<AnimationPropertyAddress> addresses;
  std::size_t locked{};
  for (const auto id : tracks)
    if (const auto* point = tracker->points.find(id)) {
      if (point->locked) ++locked; else addresses.push_back({tracker_id, tracking_enabled_address(id)});
    }
  const auto locked_text = tracking_locked_text(locked);
  if (addresses.empty()) { if (locked) status(locked_text); return {!locked, locked_text}; }
  const auto result = editor_.timeline.component_animation_command(addresses, ComponentKeyCommand::set);
  if (result.ok && locked) status(locked_text);
  return result;
}
ActionResult TrackingCommands::set_locked(Uuid tracker_id, const std::vector<Uuid>& tracks, bool locked) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before locking tracks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  const auto indices = record_indices(tracker.points);
  bool changed{};
  for (const auto id : tracks)
    if (const auto at = indices.find(id); at != indices.end() && tracker.points[at->second].locked != locked) {
      tracker.points.write(at->second).locked = locked; changed = true;
    }
  if (!changed) return {true, {}};
  return editor_.structural_action(locked ? (tracks.size() == 1 ? "Lock Track" : "Lock Tracks") : (tracks.size() == 1 ? "Unlock Track" : "Unlock Tracks"),
      [&] { return document.motion_tracking.set(tracker); });
}
ActionResult TrackingCommands::set_key_smooth(Uuid tracker_id, const std::vector<Uuid>& tracks, int frames) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before changing Key Smooth"};
  const auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  frames = std::clamp(frames, 0, kTrackingKeySmoothMax);
  auto tracker = *current;
  const auto indices = record_indices(tracker.points);
  bool changed{};
  std::size_t locked{};
  for (const auto id : tracks) {
    const auto at = indices.find(id);
    if (at == indices.end()) continue;
    if (tracker.points[at->second].locked) { ++locked; continue; }
    if (tracker.points[at->second].key_smooth == frames) continue;
    tracker.points.write(at->second).key_smooth = frames; changed = true;
  }
  const auto locked_text = tracking_locked_text(locked);
  if (locked && locked == tracks.size()) { status(locked_text); return {false, locked_text}; }
  if (!changed) return {true, {}};
  // A job setting edited by a scrub field: one undo step, or the open edit transaction's.
  auto candidate = document;
  if (!candidate.motion_tracking.set(std::move(tracker))) return {false, "Invalid Key Smooth"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Set Key Smooth", before);
  if (locked) status(locked_text);
  return {true, {}};
}
ActionResult TrackingCommands::rename(Uuid tracker_id, const std::vector<Uuid>& tracks, const std::string& name) {
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (name.empty() || name.size() > 1024) return {false, "Enter a track name"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  const auto indices = record_indices(tracker.points);
  std::size_t number{};
  bool changed{};
  for (const auto id : tracks) {
    const auto at = indices.find(id);
    if (at == indices.end()) continue;
    const auto value = tracks.size() == 1 ? name : name + " " + std::to_string(++number);
    if (tracker.points[at->second].name == value) continue;
    tracker.points.write(at->second).name = value; changed = true;
  }
  if (!changed) return {true, {}};
  return editor_.structural_action(tracks.size() == 1 ? "Rename Track" : "Rename Tracks", [&] { return document.motion_tracking.set(tracker); });
}
ActionResult TrackingCommands::erase(Uuid tracker_id, const std::vector<Uuid>& tracks) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before deleting tracks"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto tracker = *current;
  // A locked track is never deleted (no question asked): the others are.
  std::vector<Uuid> deleted;
  std::size_t locked{};
  for (const auto id : tracks)
    if (const auto* point = current->points.find(id)) { if (point->locked) ++locked; else deleted.push_back(id); }
  const auto locked_text = tracking_locked_text(locked);
  if (deleted.empty()) { if (locked) status(locked_text); return {!locked, locked_text}; }
  // IDs are UUIDv7 values: a deleted track's identity is never issued again.
  if (!tracker.points.erase(deleted)) return {true, {}};
  std::vector<std::uint32_t> removed; removed.reserve(deleted.size());
  for (const auto id : deleted) removed.push_back(id.handle());
  std::ranges::sort(removed);
  const auto result = editor_.structural_action(deleted.size() == 1 ? "Delete Track" : "Delete Tracks", [&] {
    if (!document.motion_tracking.set(tracker)) return false;
    // A deleted track takes its channel animation (attach offset, Enabled) with it, in the same undo step.
    std::vector<Uuid> animation;
    for (const auto& track : document.base_animation_tracks())
      if (track.owner == tracker_id)
        if (const auto channel = tracking_channel_of_address(track.property); channel && std::ranges::binary_search(removed, channel->first.handle()))
          animation.push_back(track.id);
    return std::ranges::all_of(animation, [&](Uuid id) { return document.delete_animation_track(id); });
  });
  if (result.ok && locked) status("Deleted " + std::to_string(deleted.size()) + (deleted.size() == 1 ? " track · " : " tracks · ") + locked_text);
  if (result.ok) {
    auto selected = selected_tracks(tracker_id);
    std::erase_if(selected, [&](Uuid id) { return std::ranges::binary_search(removed, id.handle()); });
    select_tracks(tracker_id, std::move(selected));
  }
  return result;
}
} // namespace vecto::core
