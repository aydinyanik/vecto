#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include "tracking_job.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

// Box settings, attach offsets, problem navigation and bounded repair (TRACK-001 P2b).
namespace vecto::core {
namespace {
// A whole-pixel box pair: pattern within its limits, search at least the pattern plus the margin.
std::pair<TrackingExtent, TrackingExtent> valid_boxes(TrackingExtent pattern, TrackingExtent search) {
  const auto axis = [](double p, double s) {
    p = std::clamp(std::round(std::isfinite(p) ? p : kTrackingPatternMin), kTrackingPatternMin, kTrackingPatternMax);
    s = std::clamp(std::round(std::isfinite(s) ? s : p), p + kTrackingSearchMargin, kTrackingSearchMax);
    return std::pair{p, s};
  };
  const auto [px, sx] = axis(pattern.x, search.x);
  const auto [py, sy] = axis(pattern.y, search.y);
  return {{px, py}, {sx, sy}};
}
} // namespace
std::string tracking_locked_text(std::size_t locked) {
  if (!locked) return {};
  return locked == 1 ? "1 track is locked — unlock it to change it" : std::to_string(locked) + " tracks are locked — unlock them to change them";
}
std::pair<TrackingExtent, TrackingExtent> tracking_resized_boxes(TrackingExtent pattern, TrackingExtent search,
    int box, int axis, double delta, Point position, double width, double height, bool* limited) noexcept {
  auto& p = axis ? pattern.y : pattern.x;
  auto& s = axis ? search.y : search.x;
  const auto at = axis ? position.y : position.x, size = axis ? height : width;
  // Distance to the nearer frame edge along the axis (whole pixels inside the frame).
  const auto edge = std::max(kTrackingPatternMin, std::floor(std::min(at, size - at)) - 1);
  if (!std::isfinite(delta)) delta = 0;
  const auto wanted = std::round((box ? s : p) + delta);
  if (box == 0) {
    const auto clamped = std::clamp(wanted, kTrackingPatternMin, std::max(kTrackingPatternMin, std::min(kTrackingPatternMax, edge)));
    p = delta > 0 ? std::max(p, clamped) : clamped; // growing never shrinks a pattern set larger elsewhere
    s = std::max(s, p + kTrackingSearchMargin);
  } else {
    const auto ceiling = std::max(std::min(kTrackingSearchMax, edge), s); // never shrinks what the frame already allows
    s = std::clamp(wanted, std::min(p + kTrackingSearchMargin, kTrackingSearchMax), std::max(p + kTrackingSearchMargin, delta > 0 ? ceiling : s));
  }
  if (limited) *limited = delta > 0 && (box ? s : p) < wanted;
  return {pattern, search};
}
ActionResult TrackingCommands::set_boxes(Uuid tracker_id, const std::vector<BoxEdit>& edits) {
  if (job_ && tracker_ == tracker_id) return {false, "Stop the current analysis before resizing tracking boxes"};
  auto& document = editor_.session_.document;
  const auto* current = document.motion_tracking.find(tracker_id);
  if (!current) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  std::unordered_map<Uuid, std::size_t> wanted;
  for (std::size_t i = 0; i < edits.size(); ++i) wanted.emplace(edits[i].track, i);
  auto tracker = *current;
  bool changed{};
  std::size_t index{}, locked{}, surfaces{};
  for (const auto& point : current->points) {
    if (const auto at = wanted.find(point.id); at != wanted.end() && point.locked) ++locked;
    else if (at != wanted.end() && point.is_surface()) ++surfaces; // a surface has a region, not boxes
    else if (at != wanted.end()) {
      const auto [pattern, search] = valid_boxes(edits[at->second].pattern, edits[at->second].search);
      if (pattern != point.pattern || search != point.search) {
        // A setting for the next run: the accepted samples stay valid and current.
        auto& edited = tracker.points.write(index);
        edited.pattern = pattern; edited.search = search; changed = true;
        placed_.erase(point.id); // an explicit box is never replaced by the automatic region
      }
    }
    ++index;
  }
  auto locked_text = tracking_locked_text(locked);
  if (surfaces) locked_text += (locked_text.empty() ? "" : " · ") + std::to_string(surfaces) +
      (surfaces == 1 ? " surface track skipped: surfaces have a tracking region, not boxes" : " surface tracks skipped: surfaces have a tracking region, not boxes");
  if (locked + surfaces == edits.size() && !edits.empty()) { status(locked_text); return {false, locked_text}; }
  if (!changed) return {true, {}};
  const auto result = editor_.structural_action(edits.size() == 1 ? "Resize Tracking Box" : "Resize Tracking Boxes",
      [&] { return document.motion_tracking.set(tracker); });
  if (result.ok && (locked || surfaces)) status(locked_text);
  return result;
}
ActionResult TrackingCommands::edit_attach(Uuid tracker_id, const std::vector<AttachEdit>& edits, const std::string& label) {
  std::vector<ChannelEdit> channels;
  channels.reserve(edits.size());
  for (const auto& edit : edits) {
    if (!std::isfinite(edit.value)) return {false, "Enter a finite attach offset"};
    channels.push_back({edit.track, edit.axis ? TrackingChannel::attach_y : TrackingChannel::attach_x,
        std::clamp(edit.value, -kTrackingAttachLimit, kTrackingAttachLimit)});
  }
  return edit_channels(tracker_id, channels, label);
}
ActionResult TrackingCommands::edit_channels(Uuid tracker_id, const std::vector<ChannelEdit>& edits, const std::string& label) {
  if (edits.empty()) return {true, {}};
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  auto candidate = document;
  // A locked track refuses every channel edit (attach and Enabled: Enabled decides which samples
  // consumers see); the unlocked tracks of the call are edited.
  std::unordered_set<Uuid> locked;
  bool unlocked{};
  for (const auto& edit : edits) {
    const auto address = tracking_channel_address(edit.track, edit.channel);
    const auto binding = bind_authored_property(address);
    const auto* point = tracker->points.find(edit.track);
    if (!binding.property || !point) return {false, "Track no longer exists"};
    if (point->locked) { locked.insert(edit.track); continue; }
    unlocked = true;
    const AnimationValue value = edit.channel == TrackingChannel::enabled ? AnimationValue{edit.value != 0} : AnimationValue{edit.value};
    // Animated: an enabled animation track keys this frame (Auto Key creates the track); a
    // disabled animation track or an unanimated channel edits the base value. Never both.
    const auto* track = document.find_base_animation_track(tracker_id, address);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(tracker_id, address, editor_.timeline_.current_frame, value,
              edit.channel == TrackingChannel::enabled ? AnimationInterpolation::step : editor_.timeline_.default_interpolation))
        return {false, "Invalid track key"};
    } else if (!binding.property->write(binding, candidate, tracker_id, value)) return {false, "Invalid track value"};
  }
  const auto locked_text = tracking_locked_text(locked.size());
  if (!unlocked) { status(locked_text); return {false, locked_text}; }
  if (candidate == document) { if (!locked.empty()) status(locked_text); return {true, {}}; }
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(label, before);
  if (!locked.empty()) status(locked_text);
  return {true, {}};
}
ActionResult TrackingCommands::go_to_source(Uuid tracker_id, const SourceFrameId& frame, bool later) {
  const auto& document = editor_.session_.document;
  const auto footage = document.motion_tracking.footage(tracker_id);
  const auto* image = document.raster.find_image(footage);
  if (!image || !image->video) return {false, "No footage — place this tracker inside a video"};
  // The timeline frame (of the clip's span) displaying that source frame, nearest the playhead;
  // a source frame between two timeline frames goes to its nearest displayed neighbour.
  const auto table = VideoTimeTable::compile(document, *image);
  const auto fps = editor_.timeline.active_timeline().fps;
  const auto cadence = image->video_source ? image->video_source->cadence(false) : nullptr;
  const auto first = static_cast<std::int64_t>(std::floor(table->start() * fps));
  const auto last = static_cast<std::int64_t>(std::ceil(table->end() * fps));
  if (last - first > 1000000) return {false, "The footage's timeline span exceeds the navigation budget"};
  std::optional<std::int64_t> best;
  double best_rank = std::numeric_limits<double>::infinity();
  for (auto f = first; f <= last; ++f) {
    const auto source = table->source(double(f) / fps);
    if (!source) continue;
    const auto mapped = video_cadence_correspondence(*source, image->video->retime.remove_duplicates, cadence.get());
    const auto shown = mapped.pending ? *source : mapped.source;
    const bool inside = shown + 1e-6 >= frame.seconds() && shown + 1e-6 < frame.end_seconds();
    // Frames showing it rank first (nearest the playhead), then the closest frames shown after it
    // (before it for `later` false: a loss is visible on its own side), then the others.
    const bool side = later ? shown >= frame.seconds() : shown < frame.end_seconds();
    const auto rank = inside ? std::abs(double(f - editor_.timeline_.current_frame)) * 1e-9 :
        (side ? 1 : 1e6) + std::abs(shown - frame.seconds());
    if (rank < best_rank) { best_rank = rank; best = f; }
  }
  if (!best) return {false, "The footage does not show that frame on the timeline"};
  return editor_.timeline.set_current_frame(static_cast<std::int32_t>(*best));
}
ActionResult TrackingCommands::go_to_problem(Uuid tracker_id, Uuid track) {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  const auto* point = tracker ? tracker->points.find(track) : nullptr;
  if (!point) return {false, "Select a track"};
  const auto inputs = analysis_inputs(tracker_id);
  const auto problem = tracking_first_problem(*tracker, *point, exclusion(tracker_id)->times(track), &inputs);
  if (!problem) return {false, "“" + point->name + "” has no lost frames or samples older than a key"};
  return go_to_source(tracker_id, problem->frame, !problem->backward);
}
ActionResult TrackingCommands::go_to_loss(Uuid tracker_id, Uuid track) {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  const auto* point = tracker ? tracker->points.find(track) : nullptr;
  if (!point) return {false, "Select a track"};
  const auto shown = displayed_source_frame(editor_.frame.scene(), editor_.session_.document.motion_tracking.footage(tracker_id));
  const auto loss = shown ? tracking_loss_start(*tracker, *point, shown->seconds()) : std::nullopt;
  if (!loss) return go_to_problem(tracker_id, track);
  return go_to_source(tracker_id, loss->frame, !loss->backward);
}
ActionResult TrackingCommands::retrack(Uuid tracker_id) {
  if (!available()) return {false, unavailable_reason()};
  if (job_) return {false, "Analysis is running; Stop accepts its valid prefix"};
  progress_->tracker = tracker_id;
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker || tracker->points.empty()) return {false, "Place a tracking point first"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker->owner));
  if (!image || !image->video) return {false, "No footage — place this tracker inside a video"};
  if (!image->video_source) return {false, "Footage is still loading"};
  if (image->digest != tracker->source.digest ||
      image->interpretation + ":" + image_decode_settings(*image) != tracker->source.interpretation)
    return {false, "Footage changed: place the tracking point on the relinked source before analyzing"};
  std::size_t locked{};
  // Enabled decides per interval (its key's frame), never at the playhead.
  const auto ids = run_tracks(tracker_id, &locked, true);
  if (ids.empty()) return {false, tracking_locked_text(locked)};
  const auto enabled = exclusion(tracker_id);
  const auto inputs = analysis_inputs(tracker_id); // samples analysed under other masks or lens are re-produced
  // One lane per bounded interval: forward and backward from each key; Key Smooth lanes blend the
  // other side of a key re-tracked in one direction only.
  std::vector<TrackingJobTrack> lanes, blends;
  std::size_t tracks{};
  auto record = tracker->points.begin();
  for (const auto id : ids) {
    while (record != tracker->points.end() && record->id != id) ++record;
    if (record == tracker->points.end()) break;
    if (record->samples && !record->samples->diagnostic.empty()) continue;
    const auto intervals = tracking_retrack_intervals(*tracker, *record, enabled->times(id), &inputs);
    for (const auto& interval : intervals) {
      lanes.push_back({*record, false, interval.direction, interval.start.seconds(), interval.last_pts, std::nullopt});
      const bool both = std::ranges::count_if(intervals, [&](const auto& other) { return other.start == interval.start; }) > 1;
      const auto key = std::ranges::find(record->anchors, interval.start, &TrackingAnchor::frame);
      if (record->key_smooth > 0 && !both && key != record->anchors.end() &&
          tracking_blend_pending(*tracker, *record, *key, interval.direction, record->key_smooth))
        blends.push_back({*record, false, -interval.direction, interval.start.seconds(), std::nullopt, std::nullopt, record->key_smooth});
    }
    tracks += !intervals.empty();
  }
  if (lanes.empty())
    return {false, std::string("Nothing to retrack — drag a lost track's marker onto its feature (a key), then Retrack; samples tracked before a later key are retracked from it") +
        (locked ? " · " + tracking_locked_text(locked) : std::string{})};
  for (auto& blend : blends) lanes.push_back(std::move(blend));
  const auto timeline = editor_.timeline.preview_playback() ? editor_.timeline.preview_timeline() : editor_.timeline.active_timeline();
  const auto start = *lanes.front().start;
  const auto intervals = lanes.size() - blends.size();
  std::string message = "Retracking " + std::to_string(intervals) + (intervals == 1 ? " interval" : " intervals") +
      (tracks == 1 ? "" : " of " + std::to_string(tracks) + " tracks");
  if (locked) message += " · " + std::to_string(locked) + (locked == 1 ? " locked track skipped" : " locked tracks skipped");
  TrackingJobRequest request{std::move(lanes), tracker->frames, tracker->source, image->video_source,
      image->video->source_in, video_source_out(*image->video), start, 1, false, true,
      std::make_shared<const Document>(document), image->id, editor_.timeline.active_timeline().fps, timeline.playback_start,
      timeline.playback_end, editor_.timeline_.current_frame, tracker_id, nullptr, nullptr, {}, {}, nullptr}; // launch() sets the shared inputs
  return launch(tracker_id, *image, std::move(request), std::move(message), tracks == 1 ? "Retrack" : "Retrack Tracks");
}
} // namespace vecto::core
