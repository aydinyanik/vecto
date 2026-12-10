#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include "tracking_job.hpp"
#include "camera_track_job.hpp"
#include "dense_cloud_job.hpp"
#include "tracking_facts.hpp"
#include "tracking_auto_masks.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
std::string frames_text(std::size_t count) { return std::to_string(count) + (count == 1 ? " frame" : " frames"); }
// The status line names where and why tracking stopped, and how to continue.
std::string tracking_loss_text(const TrackingJobSnapshot& snapshot, bool surface) {
  const auto reason = [&]() -> std::string {
    if (surface) switch (snapshot.loss) {
      case AnalysisLoss::edge: return "the tracking region left the footage";
      case AnalysisLoss::texture: return "the tracking region has too little of the frame or detail";
      case AnalysisLoss::unreliable: return "the surface fit became unreliable (occlusion, blur or a folded quad)";
      case AnalysisLoss::masked: return "the analysis masks cover too much of the tracking region";
      default: return "the surface no longer matches its key (occlusion, blur or lighting; an exclusion can cut such areas out)";
    }
    switch (snapshot.loss) {
      case AnalysisLoss::edge: return "the pattern left the footage";
      case AnalysisLoss::motion: return "the feature moved farther than the search area";
      case AnalysisLoss::texture: return "the pattern has too little detail";
      case AnalysisLoss::unreliable: return "the match became unreliable (occlusion or blur)";
      case AnalysisLoss::budget: return "too many tracks were lost at once to relocalise it (relocalisation memory full)";
      case AnalysisLoss::masked: return "an analysis mask covers the pattern (it relocalises once the pattern is clear again)";
      case AnalysisLoss::changed: case AnalysisLoss::none: break;
    }
    return "the feature changed too much (occlusion, blur or lighting)";
  }();
  return "Lost" + (snapshot.timeline_frame ? " at frame " + std::to_string(*snapshot.timeline_frame) : std::string{}) + " — " + reason +
      (surface ? "; drag its corners back onto the surface, then track on (" : "; drag the marker back onto the feature, then track on (") +
      frames_text(snapshot.tracked) + " tracked)";
}
} // namespace
bool tracking_position_usable(Point p, const SourceImageDomain& domain) noexcept {
  return std::isfinite(p.x) && std::isfinite(p.y) && p.x >= 10 && p.y >= 10 &&
      p.x < double(domain.width) - 10 && p.y < double(domain.height) - 10;
}
TrackingCommands::TrackingCommands(EditorCore& editor)
    : editor_(editor), progress_(std::make_unique<TrackingProgress>()), facts_(std::make_unique<TrackingFactsCache>()),
      surface_keys_(std::make_shared<TrackingSurfaceKeys>()) {}
const TrackingProgress& TrackingCommands::progress() const noexcept { return *progress_; }
TrackingCommands::~TrackingCommands() = default;
bool TrackingCommands::available() const { return motion_analysis_available(); }
std::string TrackingCommands::unavailable_reason() const {
  return available() ? std::string{} : "Motion analysis unavailable: provision tools/setup_opencv.py --build and rebuild with VECTO_ENABLE_MOTION_ANALYSIS";
}
void TrackingCommands::status(std::string message) {
  // A message describes one document state; undo/redo or later edits supersede it.
  progress_->message = std::move(message);
  progress_->document = editor_.session_.document.id(); progress_->revision = editor_.session_.document.mutation_revision();
  // An idle message belongs to the selected tracker, whose status line shows it (also before any run).
  if (const auto selected = editor_.session_.selection.primary;
      !progress_->running && selected && editor_.session_.document.motion_tracking.find(*selected)) progress_->tracker = *selected;
}
ActionResult TrackingCommands::create(Uuid footage, CreationMode) {
  auto& document = editor_.session_.document;
  if (document.motion_tracking.find(footage)) footage = document.motion_tracking.footage(footage);
  const auto* image = document.raster.find_image(footage);
  if (!image || !image->video) return {false, "Select a video to create its Motion Tracker"};
  if (document.effective_lock(footage, LockScope::hierarchy) || document.effective_lock(footage, LockScope::full_branch))
    return {false, "Footage or its parent is locked"};
  if (const auto* existing = document.motion_tracking.for_footage(footage))
    return editor_.session.set_selection(existing->owner);
  const auto* board = document.owning_artboard(footage);
  if (!board) return {false, "Footage has no artboard"};
  MotionTrackerIntent tracker;
  ImagePixels domain;
  domain.width = static_cast<unsigned>(image->width); domain.height = static_cast<unsigned>(image->height);
  tracker.source = tracking_source_identity(*image, domain);
  const HierarchyTarget target{board->id, footage, document.children_of(footage)->size()};
  // Tracking has a required video parent. Normal/Shift use identity-local child
  // insertion; sibling/wrapper modifiers cannot change that source relationship.
  return editor_.structural_action("Create Motion Tracker", [&] {
    tracker.owner = document.create_group(target, {}, "Motion Tracker");
    if (tracker.owner.empty() || !document.motion_tracking.set(tracker)) return false;
    editor_.session_.selection.ordered = {tracker.owner}; editor_.session_.selection.primary = tracker.owner;
    return true;
  });
}
ActionResult TrackingCommands::arm(Uuid footage, CreationMode mode) {
  if (!available()) return {false, unavailable_reason()};
  if (job_) return {false, "Stop the current analysis before placing a point"};
  const auto* selected_tracker = editor_.session_.document.motion_tracking.find(footage);
  const auto made = selected_tracker ? editor_.session.set_selection(footage) : create(footage, mode);
  if (!made.ok) return made;
  const auto& document = editor_.session_.document;
  const auto selected = editor_.session_.selection.primary;
  footage = selected ? document.motion_tracking.footage(*selected) : Uuid{};
  const auto* image = document.raster.find_image(footage);
  if (!image || !image->video_source) return {false, "Footage is unavailable"};
  const auto* tracker = document.motion_tracking.find(*selected);
  if (!tracker->points.empty() && image->digest != tracker->source.digest)
    return {false, "Different footage — restore this tracker's original video"};
  armed_ = footage; armed_tracker_ = *selected; surface_mode_ = false; picks_.clear();
  progress_->tracker = *selected; progress_->footage = footage;
  status("Click textured features on the footage to add tracks");
  return {true, progress_->message};
}
void TrackingCommands::disarm() { armed_.reset(); armed_tracker_ = {}; surface_mode_ = false; picks_.clear(); }
ActionResult TrackingCommands::place(Point position) {
  if (!armed_) return {false, "Activate Point Track first"};
  const auto displayed = displayed_source_plate(editor_.frame.scene(), *armed_);
  if (!displayed) return {false, "No displayed source frame available"};
  return place(position, *displayed);
}
ActionResult TrackingCommands::place(Point position, const SourcePlate& displayed) {
  if (!armed_) return {false, "Activate Point Track first"};
  if (surface_mode_) return pick_surface_corner(position, displayed);
  if (job_) return {false, "Stop the current analysis before placing a point"};
  const auto footage = *armed_;
  auto& document = editor_.session_.document;
  const auto* image = document.raster.find_image(footage);
  const auto* current = document.motion_tracking.find(armed_tracker_);
  if (!image || !image->video_source || !image->video || !current || document.motion_tracking.footage(current->owner) != footage) return {false, "Footage is unavailable"};
  const auto& domain = displayed.domain;
  if (!tracking_position_usable(position, domain)) return {false, "Choose a feature inside the footage, away from its edge"};
  if (current->points.size() >= kTrackingPointLimit) return {false, "This tracker holds the maximum number of tracks"};
  auto tracker = *current;
  if (document.effective_lock(tracker.owner, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  const auto identity = tracking_source_identity(*image, displayed);
  if (!tracker.points.empty() && identity != tracker.source)
    return {false, "Different footage — restore this tracker's original video"};
  // Samples of deleted tracks of another source no longer constrain the frame table.
  if (tracker.points.empty() && !(identity == tracker.source)) { tracker.frames.reset(); tracker.algorithm.clear(); }
  tracker.source = identity;
  PointTrackIntent point; point.id = make_uuid_v7(); point.name = next_tracking_point_name(tracker.points);
  point.seed = position; point.seed_frame = displayed.frame; point.anchors = {{displayed.frame, position}};
  // Resolution default at the click (no pixels: the plate may be a resident cached
  // frame); the first run refines it for local texture on the exact decoded seed frame.
  const auto region = tracking_default_region(domain.width, domain.height, position);
  point.pattern = region.pattern; point.search = region.search;
  const auto id = point.id; const auto revision = point.input_revision;
  tracker.points.push_back(std::move(point));
  const auto result = editor_.structural_action("Add Tracking Point", [&] { return document.motion_tracking.set(tracker); });
  if (result.ok) {
    // Point mode stays on for further clicks; the new track is the sole track selection.
    *progress_ = {}; progress_->tracker = tracker.owner; progress_->footage = footage;
    placed_[id] = revision; select_tracks(tracker.owner, {id});
  }
  return result;
}
ActionResult TrackingCommands::start(Uuid tracker_id, int direction, bool single_step) {
  return start_run(tracker_id, direction, single_step, nullptr);
}
ActionResult TrackingCommands::start(Uuid tracker_id, const RunRange& range) {
  return start_run(tracker_id, range.to < range.from ? -1 : 1, false, &range);
}
ActionResult TrackingCommands::start_run(Uuid tracker_id, int direction, bool single_step, const RunRange* range) {
  if (!available()) return {false, unavailable_reason()};
  if (job_ || camera_job_) return {false, "Analysis is running; Stop accepts its valid prefix"};
  if (dense_running()) return {false, "Analysis is running; Stop it first"};
  // A refusal below is this tracker's status (also right after opening a document).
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
  const auto cadence = image->video_source->cadence(false);
  const int current = range ? range->from : editor_.timeline_.current_frame;
  const auto sample = video_frame_correspondence(document, *image, current / editor_.timeline.active_timeline().fps, cadence.get());
  if (!sample.active) return {false, "The footage is not shown at the playhead — move the playhead onto the footage"};
  std::size_t locked{};
  const auto ids = run_tracks(tracker_id, &locked, false, current);
  if (ids.empty()) return {false, locked ? (locked == 1 ? "The track is locked — unlock it to track it" : "Every track to run is locked — unlock them to track them") :
      selected_tracks(tracker_id).empty() ? "Every track is disabled on this frame" : "The selected tracks are disabled on this frame"};
  auto start_time = sample.source;
  if (range) start_time = range->shown.seconds();
  else if (const auto shown = displayed_source_frame(editor_.frame.scene(), image->id)) start_time = shown->seconds();
  else if (sample.pending) return {false, "No displayed source-frame identity available"};
  const auto within = [&](const SourceFrameId& frame) {
    return start_time >= frame.seconds() - 1e-7 && start_time < frame.end_seconds() - 1e-7;
  };
  // A track starts from its seed, a manual anchor or a valid, current sample on this frame;
  // a track whose marker shows a loss here resumes from its last valid frame before it.
  std::vector<TrackingJobTrack> tracks;
  std::string refusal;
  std::optional<double> snapped;
  std::size_t resumed{}, relocated{}, smoothed{};
  std::vector<TrackingJobTrack> blends; // Key Smooth lead-ins, after every tracking lane
  // run_tracks lists tracks in record order: one forward walk finds every record.
  auto record = tracker->points.begin();
  const auto enabled = exclusion(tracker_id);
  for (const auto id : ids) {
    while (record != tracker->points.end() && record->id != id) ++record;
    if (record == tracker->points.end()) break;
    const auto& point = *record;
    if (point.samples && !point.samples->diagnostic.empty()) { refusal = "Result not loaded — free memory and reopen before resuming"; continue; }
    std::optional<double> at, resume, attempt_from;
    // The key the run starts from (the seed is the first key).
    const auto key = std::ranges::find_if(point.anchors, [&](const auto& a) { return within(a.frame); });
    const bool keyed = within(point.seed_frame) || key != point.anchors.end();
    if (within(point.seed_frame)) at = point.seed_frame.seconds();
    else if (key != point.anchors.end()) at = key->frame.seconds();
    else if (const auto valid = tracking_sample(*tracker, point, start_time, enabled->times(id))) at = valid->frame.seconds();
    else if (const auto before = tracking_resume_sample(*tracker, point, start_time, direction)) {
      resume = before->frame.seconds();
      // The playhead beyond the held loss: relocalise on the playhead frame (the frames in
      // between become a gap) instead of repeating the window that already failed.
      if (const auto loss = tracking_loss_start(*tracker, point, start_time);
          loss && (direction < 0 ? start_time < loss->frame.seconds() - 1e-7 : start_time >= loss->frame.end_seconds() - 1e-7))
        attempt_from = start_time;
    } else {
      if (refusal.empty()) refusal = "Place a manual anchor on the current frame before tracking";
      continue;
    }
    if (at) snapped = at;
    const auto placed = placed_.find(id);
    tracks.push_back({point, placed != placed_.end() && placed->second == point.input_revision && within(point.seed_frame), 0, resume,
        std::nullopt, attempt_from});
    resumed += resume.has_value(); relocated += attempt_from.has_value();
    // Key Smooth: a run from a key first re-tracks the frames leading into it and blends them in
    // (not again when they already carry this key's blend with this N).
    if (keyed && point.key_smooth > 0 && !single_step && key != point.anchors.end() &&
        tracking_blend_pending(*tracker, point, *key, direction, point.key_smooth)) {
      blends.push_back({point, false, direction < 0 ? 1 : -1, at, std::nullopt, std::nullopt, point.key_smooth});
      ++smoothed;
    }
  }
  if (tracks.empty()) return {false, refusal};
  for (auto& blend : blends) tracks.push_back(std::move(blend));
  if (snapped) start_time = *snapped;
  const auto timeline = editor_.timeline.preview_playback() ? editor_.timeline.preview_timeline() : editor_.timeline.active_timeline();
  if (!single_step && (current < timeline.playback_start || current > timeline.playback_end))
    return {false, "Move the playhead inside the playback range before tracking"};
  if (range && (range->to < timeline.playback_start || range->to > timeline.playback_end))
    return {false, "End the tracking range inside the playback range"};
  std::string message = image->video->retime.interpolation == VideoInterpolation::nearest ? "Tracking" :
      "Tracking source frames — synthetic display interpolation may differ";
  if (resumed) message += relocated == resumed ? (resumed == 1 ? " · relocalising the lost track on this frame" :
      " · relocalising " + std::to_string(resumed) + " lost tracks on this frame") :
      resumed == 1 ? " · relocalising the lost track first" : " · relocalising " + std::to_string(resumed) + " lost tracks first";
  const auto skipped = ids.size() - (tracks.size() - smoothed);
  if (skipped) message += " · " + std::to_string(skipped) + (skipped == 1 ? " track has" : " tracks have") + " no position on this frame";
  if (locked) message += " · " + std::to_string(locked) + (locked == 1 ? " locked track skipped" : " locked tracks skipped");
  if (smoothed) message += " · Key Smooth on " + std::to_string(smoothed) + (smoothed == 1 ? " track" : " tracks");
  TrackingJobRequest request{std::move(tracks), tracker->frames, tracker->source, image->video_source,
      image->video->source_in, video_source_out(*image->video), start_time, direction < 0 ? -1 : 1, single_step, false,
      std::make_shared<const Document>(document), image->id, editor_.timeline.active_timeline().fps, range ? std::min(range->from, range->to) : timeline.playback_start,
      range ? std::max(range->from, range->to) : timeline.playback_end, current, tracker_id, nullptr, nullptr, {}, {}, nullptr}; // launch() sets the shared inputs
  return launch(tracker_id, *image, std::move(request), std::move(message), "Accept Point Tracking");
}
ActionResult TrackingCommands::launch(Uuid tracker_id, const ImageIntent& source, TrackingJobRequest request, std::string message,
    std::string label) {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  const auto* image = &source;
  if (!tracker) return {false, "Select a Motion Tracker"};
  request.surface_keys = surface_keys_;
  // Analysis inputs from the run's own snapshot: what its results record and what it masks with.
  request.lens = tracker->lens;
  if (request.document) {
    request.masks = TrackingMaskSampler::make(request.document, tracker_id);
    if (const auto reason = tracking_auto_masks_unavailable(tracker->auto_masks); !reason.empty()) return {false, reason};
    request.auto_masks = TrackingAutoMaskProducer::make(tracker->auto_masks, tracking_auto_mask_footage(request.source));
    // The snapshot is the current document: its inputs are the memoised current ones.
    request.inputs = analysis_inputs(tracker_id);
  }
  // run_: each track once, in the order of its first lane (the job's live-sample slots).
  // Record indices come from one walk over the records (constant work per track).
  run_.clear();
  std::unordered_map<Uuid, std::size_t> slots;
  for (const auto& track : request.tracks)
    if (slots.emplace(track.point.id, run_.size()).second) run_.push_back({track.point.id, track.point.input_revision, 0});
  std::size_t index{};
  for (const auto& point : tracker->points) {
    if (const auto at = slots.find(point.id); at != slots.end()) run_[at->second].index = index;
    ++index;
  }
  try {
    job_ = std::make_unique<TrackingJob>(std::move(request));
  } catch (const std::exception& e) { run_.clear(); return {false, e.what()}; }
  run_label_ = std::move(label);
  disarm(); // starting a run ends Point mode
  document_ = document.id(); tracker_ = tracker_id; run_frames_ = tracker->frames;
  source_ = image->video_source; source_digest_ = image->digest; source_locator_ = image->locator;
  source_interpretation_ = image->interpretation + ":" + image_decode_settings(*image);
  source_timing_ = std::make_shared<const VideoIntent>(*image->video);
  session_generation_ = editor_.session.document_session_generation(); restore_generation_ = editor_.session.document_restore_generation();
  *progress_ = {}; progress_->running = true; progress_->tracker = tracker_id; progress_->footage = image->id;
  for (std::uint32_t lane = 0; lane < run_.size(); ++lane) { progress_->tracks.push_back(run_[lane].id); progress_->lanes.emplace(run_[lane].id, lane); }
  progress_->message = std::move(message);
  displayed_.reset(); followed_at_ = {}; return {true, {}};
}
void TrackingCommands::stop() {
  if (job_) { job_->stop(); progress_->message = "Stopping — keeping tracked frames"; }
  if (camera_job_) { camera_job_->stop(); progress_->message = "Stopping — keeping the tracked automatic tracks"; }
  if (dense_running()) stop_dense();
}
bool TrackingCommands::poll(bool allow_follow) {
  const bool picks = sync_surface_picks();
  if (camera_job_) return poll_camera(allow_follow) || picks;
  if (dense_running()) return poll_dense() || picks;
  if (!job_) return picks;
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_);
  const auto* image = tracker ? document.raster.find_image(document.motion_tracking.footage(tracker->owner)) : nullptr;
  // Constant work per running track: each run track knows its record index (records
  // cannot move while this tracker runs; a moved one is found once and re-indexed).
  const auto inputs_kept = [&] {
    if (!tracker || tracker->frames != run_frames_) return false;
    for (auto& run : run_) {
      if (run.index >= tracker->points.size() || tracker->points[run.index].id != run.id) {
        const auto found = tracker->points.index(run.id);
        if (!found) return false;
        run.index = *found;
      }
      if (tracker->points[run.index].input_revision != run.input_revision) return false;
    }
    return true;
  };
  if (!editor_.session_.document_open || document.id() != document_ ||
      session_generation_ != editor_.session.document_session_generation() || restore_generation_ != editor_.session.document_restore_generation() ||
      !inputs_kept() || !image || image->digest != source_digest_ ||
      image->locator != source_locator_ || image->video_source != source_ || !image->video || *image->video != *source_timing_ ||
       image->interpretation + ":" + image_decode_settings(*image) != source_interpretation_) {
    job_.reset(); run_.clear(); progress_->running = false; status("Analysis discarded: inputs or document changed"); return true;
  }
  const auto snapshot = job_->snapshot();
  const bool changed = snapshot.completed != progress_->completed || snapshot.finished;
  progress_->completed = snapshot.completed; progress_->recent = snapshot.recent; progress_->lost = snapshot.lost;
  const auto now = std::chrono::steady_clock::now();
  if (follow && allow_follow && !editor_.session.transaction_active() &&
      (snapshot.finished || now - followed_at_ >= std::chrono::milliseconds(33)) &&
      snapshot.pixels && snapshot.pixels != displayed_) {
    followed_at_ = now;
    displayed_ = snapshot.pixels; source_->adopt(displayed_);
    if (snapshot.timeline_frame) (void)editor_.timeline.set_current_frame(*snapshot.timeline_frame, true);
  }
  if (!snapshot.finished) return changed;
  // Let an in-progress numeric/drag gesture finish before creating the result history entry.
  if (editor_.session.transaction_active()) return changed;
  auto value = *tracker;
  job_.reset(); run_.clear(); progress_->running = false;
  if (snapshot.frames && !snapshot.results.empty()) {
    // One structural action for the whole run, however many tracks.
    value.frames = snapshot.frames; value.algorithm = snapshot.algorithm;
    std::unordered_map<Uuid, std::size_t> indices;
    std::size_t i{};
    for (const auto& point : value.points) indices.emplace(point.id, i++);
    for (const auto& result : snapshot.results) {
      const auto at = indices.find(result.id);
      if (at == indices.end()) continue;
      auto& point = value.points.write(at->second);
      point.samples = result.samples;
      // Provenance: the boxes and reference frame each produced span used.
      for (const auto& span : result.provenance) add_tracking_provenance(point.provenance, span);
      if (result.region) {
        point.pattern = result.region->pattern; point.search = result.region->search;
        placed_.erase(result.id);
      }
    }
    const auto accepted = editor_.structural_action(run_label_, [&] { return editor_.session_.document.motion_tracking.set(value); });
    if (!accepted.ok) { status(accepted.message); return true; }
    // A single track stops at its first loss and is left selected, ready to drag-correct.
    if (snapshot.results.size() == 1 && snapshot.lost) select_tracks(tracker_, {snapshot.results.front().id});
  }
  std::string message;
  if (!snapshot.error.empty()) message = snapshot.error;
  else if (snapshot.results.size() <= 1) {
    const bool repair = run_label_.starts_with("Retrack");
    const auto* lost = snapshot.results.size() == 1 ? value.points.find(snapshot.results.front().id) : nullptr;
    message = snapshot.lost ? tracking_loss_text(snapshot, lost && lost->is_surface()) :
        snapshot.stopped ? "Stopped — " + frames_text(snapshot.tracked) + " tracked and kept" :
        repair ? "Retracked — " + frames_text(snapshot.tracked) + " re-produced from the key" :
        "Tracking complete — " + frames_text(snapshot.tracked) + (snapshot.range_end ? ", reached the end of the range" : "");
    if (snapshot.region && snapshot.region->weak_texture) message += " · little detail here; a corner or high-contrast detail tracks more reliably";
  } else {
    const auto tracks = std::to_string(snapshot.results.size()) + " tracks";
    message = snapshot.stopped ? "Stopped — " + tracks + " kept their tracked frames" :
        "Tracking complete — " + tracks + ", up to " + frames_text(snapshot.tracked) + (snapshot.range_end ? ", reached the end of the range" : "");
    if (snapshot.lost_tracks) message += " · " + std::to_string(snapshot.lost_tracks) + " lost";
    if (snapshot.budget_tracks) message += " (" + std::to_string(snapshot.budget_tracks) + " not relocalised: relocalisation memory full)";
  }
  if (snapshot.error.empty() && snapshot.reacquired)
    message += " · " + std::to_string(snapshot.reacquired) + (snapshot.reacquired == 1 ? " loss" : " losses") + " relocalised";
  if (image->video->retime.interpolation != VideoInterpolation::nearest)
    message += " · source frames; synthetic display interpolation may differ";
  status(std::move(message));
  return true;
}
} // namespace vecto::core
