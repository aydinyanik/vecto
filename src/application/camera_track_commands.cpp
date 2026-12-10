// Camera Track and Solve commands (TRACK-003 T3a-1; motion-tracking.md 4.9, 5, 11.3-11.5).
#include "camera_scene_content.hpp"
#include "camera_track_job.hpp"
#include "tracking_auto_masks.hpp"
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tracking.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_family.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/length_unit.hpp"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <variant>

namespace vecto::core {
namespace {
std::string fixed(double value, int digits) { char t[48]; std::snprintf(t, sizeof t, "%.*f", digits, value); return t; }
std::string count_text(std::size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
// A source frame's number (the Tracks list's Frames column) for the solve warning's range.
std::function<std::string(std::int64_t)> source_frame_label(const MotionTrackerIntent& tracker, const ImageIntent* image) {
  const double fps = image && image->video ? image->video->frames_per_second : 0;
  const auto frames = tracker.frames;
  return [frames, fps](std::int64_t pts) {
    if (!frames || fps <= 0) return std::to_string(pts);
    return std::to_string(std::llround((double(pts) - double(frames->origin_pts)) * frames->time_base_num / frames->time_base_den * fps));
  };
}
// Whether the job's inputs are unchanged: what the solve reads or a run replaces (ids, samples,
// Enabled, automatic, kind, attach offset). Cosmetic edits (name, colour, lock) do not count (m4).
bool same_solve_inputs(const TrackRecords& now, const TrackRecords& launched) {
  if (now.size() != launched.size()) return false;
  auto other = launched.begin();
  for (const auto& point : now) {
    const auto& was = *other; ++other;
    if (point.id != was.id || point.enabled != was.enabled || point.automatic != was.automatic || point.is_surface() != was.is_surface() ||
        point.attach != was.attach || point.anchors != was.anchors)
      return false;
    if (point.samples != was.samples && (!point.samples || !was.samples || point.samples->encoded != was.samples->encoded)) return false;
  }
  return true;
}
} // namespace

std::uint64_t tracking_enabled_keys_fingerprint(const AnimationTrack& track) {
  ContentHasher hash;
  hash << std::string_view("tracking-enabled-keys-1") << track.enabled << std::uint64_t(track.keys.size());
  for (const auto& key : track.keys)
    hash << std::string_view(key.id.text()) << key.frame << (std::holds_alternative<bool>(key.value) && std::get<bool>(key.value))
         << int(key.interpolation);
  const auto value = hash.finish().low;
  return value ? value : 1;
}

bool tracking_track_corrected(const PointTrackIntent& point, const AnimationTrack* enabled) {
  const bool generated_name = point.name.starts_with("Auto ") && point.name.size() > 5 &&
      std::ranges::all_of(std::string_view(point.name).substr(5), [](char c) { return c >= '0' && c <= '9'; });
  if (point.locked || !generated_name || point.anchors.size() > 1 || point.input_revision > 1 || !point.enabled || point.attach != Point{})
    return true;
  return enabled && (!point.cleanup_keys || tracking_enabled_keys_fingerprint(*enabled) != point.cleanup_keys);
}

KeptAutomaticTracks kept_automatic_tracks(const Document& doc, const Uuid& tracker_id, const MotionTrackerIntent& tracker) {
  std::unordered_set<Uuid> referenced;
  std::unordered_map<Uuid, const AnimationTrack*> enabled;
  for (const auto& stack : doc.object_constraints.all())
    for (const auto& tag : stack.tags)
      for (const auto& target : tag.targets)
        if (target.track && target.object == tracker_id) referenced.insert(target.track->track);
  for (const auto& track : graph_sampled_tracks(doc, tracker_id)) referenced.insert(track);
  for (const auto& animation : doc.base_animation_tracks())
    if (animation.owner == tracker.owner)
      if (const auto channel = tracking_channel_of_address(animation.property)) {
        // Enabled keys only say where the track itself is valid: they make a track corrected (when
        // the user set them), never linked; keyed attach offsets link it.
        if (channel->second == TrackingChannel::enabled) enabled.emplace(channel->first, &animation);
        else referenced.insert(channel->first);
      }
  KeptAutomaticTracks kept;
  for (const auto& point : tracker.points) {
    if (!point.automatic) continue;
    if (referenced.contains(point.id)) kept.linked.insert(point.id);
    else if (const auto at = enabled.find(point.id); tracking_track_corrected(point, at == enabled.end() ? nullptr : at->second))
      kept.corrected.insert(point.id);
  }
  return kept;
}

ActionResult TrackingCommands::camera_track(Uuid tracker) { return launch_camera(tracker, true); }
ActionResult TrackingCommands::solve_camera(Uuid tracker, bool refine) { return launch_camera(tracker, false, refine); }

ActionResult TrackingCommands::launch_camera(Uuid tracker_id, bool track, bool refine) {
  if (!available()) return {false, unavailable_reason()};
  if (!camera_solver_available()) return {false, "Camera solving is not available in this build"};
  if (job_ || camera_job_ || dense_running()) return {false, "Analysis is running; Stop it first"};
  if (const auto* current = editor_.session_.document.motion_tracking.find(tracker_id);
      current && (refine || current->solve_settings.mode == CameraSolveMode::refine) && (!current->solve || current->solve->cameras.empty()))
    return {false, "Refine starts from an accepted camera solve: solve with Auto first"};
  progress_->tracker = tracker_id;
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  const auto footage = document.motion_tracking.footage(tracker->owner);
  const auto* image = document.raster.find_image(footage);
  if (!image || !image->video) return {false, "No footage — place this tracker inside a video"};
  if (!image->video_source) return {false, "Footage is still loading"};
  if (!tracker->points.empty() && (image->digest != tracker->source.digest ||
      image->interpretation + ":" + image_decode_settings(*image) != tracker->source.interpretation))
    return {false, "Footage changed: restore this tracker's original video"};
  auto intent = *tracker;
  if (track) {
    const auto displayed = displayed_source_plate(editor_.frame.scene(), footage);
    if (!displayed) return {false, "The footage is not shown at the playhead — move the playhead onto the footage"};
    const auto identity = tracking_source_identity(*image, *displayed);
    if (!tracker->points.empty() && identity != tracker->source) return {false, "Different footage — restore this tracker's original video"};
    if (tracker->points.empty() && !(identity == tracker->source)) { intent.frames.reset(); intent.algorithm.clear(); }
    intent.source = identity;
  } else if (!tracker->frames || std::ranges::none_of(tracker->points, [](const PointTrackIntent& p) { return !p.is_surface() && p.samples; })) {
    return {false, "Nothing to solve yet: run Camera Track first"};
  }
  const auto& timeline = editor_.timeline.preview_playback() ? editor_.timeline.preview_timeline() : editor_.timeline.active_timeline();
  CameraTrackRequest request;
  request.track = track; request.refine = refine && !track;
  request.document = std::make_shared<const Document>(document);
  request.tracker = tracker_id; request.footage = footage;
  request.intent = std::move(intent);
  request.reader_source = image->video_source;
  request.fps = editor_.timeline.active_timeline().fps;
  request.timeline_begin = timeline.playback_start; request.timeline_end = timeline.playback_end;
  request.masks = TrackingMaskSampler::make(request.document, tracker_id);
  if (track) {
    // Auto Masks act on the features Camera Track detects; Solve alone reads the tracks as they are.
    if (const auto reason = tracking_auto_masks_unavailable(tracker->auto_masks); !reason.empty()) return {false, reason};
    request.auto_masks = TrackingAutoMaskProducer::make(tracker->auto_masks, tracking_auto_mask_footage(request.intent.source));
  }
  request.inputs = analysis_inputs(tracker_id);
  if (track) {
    const auto kept = kept_automatic_tracks(document, tracker_id, *tracker);
    for (const auto* set : {&kept.linked, &kept.corrected}) request.keep.insert(request.keep.end(), set->begin(), set->end());
  }
  try {
    camera_job_ = std::make_unique<CameraTrackJob>(std::move(request));
  } catch (const std::exception& e) { return {false, e.what()}; }
  disarm();
  document_ = document.id(); tracker_ = tracker_id; run_frames_ = tracker->frames;
  source_ = image->video_source; source_digest_ = image->digest; source_locator_ = image->locator;
  source_interpretation_ = image->interpretation + ":" + image_decode_settings(*image);
  source_timing_ = std::make_shared<const VideoIntent>(*image->video);
  session_generation_ = editor_.session.document_session_generation(); restore_generation_ = editor_.session.document_restore_generation();
  *progress_ = {}; progress_->running = true; progress_->tracker = tracker_id; progress_->footage = footage;
  progress_->message = track ? "Camera Track — detecting and tracking features" : "Solving the camera";
  displayed_.reset(); followed_at_ = {};
  return {true, {}};
}

bool TrackingCommands::poll_camera(bool allow_follow) {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_);
  const auto* image = tracker ? document.raster.find_image(document.motion_tracking.footage(tracker->owner)) : nullptr;
  const auto& launched = camera_job_->request();
  // Stale-result rejection: the document session, the tracker's tracks and analysis inputs or the
  // footage changed since the job's snapshot.
  if (!editor_.session_.document_open || document.id() != document_ || session_generation_ != editor_.session.document_session_generation() ||
      restore_generation_ != editor_.session.document_restore_generation() || !tracker || !image || !image->video ||
      !same_solve_inputs(tracker->points, launched.intent.points) || !same_tracking_frames(tracker->frames, run_frames_) ||
      tracker->lens != launched.intent.lens || tracker->masks != launched.intent.masks ||
      tracker->solve_settings != launched.intent.solve_settings || image->digest != source_digest_ || image->locator != source_locator_ ||
      image->video_source != source_ || *image->video != *source_timing_ ||
      image->interpretation + ":" + image_decode_settings(*image) != source_interpretation_) {
    camera_job_.reset(); progress_->running = false; status("Camera solve discarded: the tracker or its footage changed while it ran"); return true;
  }
  const auto snapshot = camera_job_->snapshot();
  const auto now = std::chrono::steady_clock::now();
  const std::string tracks = snapshot.tracks ? " · " + count_text(snapshot.tracks, "track", "tracks") : std::string{};
  auto message = snapshot.stage.empty() ? std::string("Camera Track — starting") : "Camera Track — " + snapshot.stage;
  if (snapshot.stage == "Tracking features")
    message += " " + std::to_string(snapshot.frames) + "/" + std::to_string(snapshot.total) + " frames · " + std::to_string(snapshot.live) + " live" + tracks;
  else message += " (" + fixed(100 * snapshot.fraction, 0) + "%)";
  const bool changed = message != progress_->message || snapshot.finished;
  progress_->message = message;
  progress_->completed = snapshot.frames;
  if (follow && allow_follow && !editor_.session.transaction_active() && now - followed_at_ >= std::chrono::milliseconds(33) &&
      snapshot.pixels && snapshot.pixels != displayed_) {
    followed_at_ = now;
    displayed_ = snapshot.pixels; source_->adopt(displayed_);
    if (snapshot.timeline_frame) (void)editor_.timeline.set_current_frame(*snapshot.timeline_frame, true);
  }
  if (!snapshot.finished || editor_.session.transaction_active()) return changed;
  const bool tracked = launched.track;
  const auto source = launched.intent.source;
  camera_job_.reset(); progress_->running = false;  // `launched` ends with the job
  // Stop accepts nothing in every phase (decode, detection, tracking, solve): the previous run's
  // tracks and solve stay untouched (review M3).
  if (snapshot.stopped) { status("Stopped — nothing changed"); return true; }
  if (!snapshot.error.empty() && !snapshot.automatic) { status("Camera Track failed — " + snapshot.error); return true; }
  if (!snapshot.automatic && !snapshot.solve) { status("Camera Track produced no result"); return true; }
  auto value = *tracker;
  std::size_t kept_linked{}, kept_corrected{};
  std::vector<Uuid> replaced;
  if (snapshot.automatic) {
    // Automatic tracks nothing links to and nobody corrected are replaced (with their channel animation,
    // below); linked and corrected ones and manual tracks keep their records bit for bit.
    value.source = source; value.frames = snapshot.frames_table; value.algorithm = snapshot.algorithm;
    const auto protection = kept_automatic_tracks(document, tracker_, *tracker);
    for (const auto& point : value.points)
      if (point.automatic && !protection.contains(point.id)) replaced.push_back(point.id);
    kept_linked = protection.linked.size(); kept_corrected = protection.corrected.size();
    (void)value.points.erase(replaced);
    for (const auto& point : *snapshot.automatic) {
      if (value.points.size() >= kTrackingPointLimit) break;
      value.points.push_back(point);
    }
    value.points.check_ids();
  }
  auto candidate = document;
  const auto frame_label = source_frame_label(value, image);  // before acceptance replaces the document
  if (snapshot.solve) {
    auto solve = snapshot.solve;
    // Revisions never repeat within a session, across undo either (review m14).
    solve->revision = std::max(tracker->solve ? tracker->solve->revision : 0, solve_revision_) + 1;
    solve_revision_ = solve->revision;
    // The default scene frame from the footage's placement on the shown frame (T3b aligns it).
    const auto* board = document.owning_artboard(tracker_);
    const auto plate = scene_plate_map(editor_.session.evaluated_document(), editor_.timeline_.current_frame, document, tracker_, value);
    // Refine keeps the accepted solution's gauge, so its world and the scene frame placing it stay.
    if (solve->diagnostics.refined && tracker->solve) { solve->scene_scale = tracker->solve->scene_scale; solve->scene_origin = tracker->solve->scene_origin; }
    else if (board && plate) set_default_scene_frame(*solve, snapshot.reference_depth, *plate, board->width, board->height);
    value.solve = std::move(solve);
    value.stale_solve = 0; // a new solve replaces the one dropped on load
  }
  if (!candidate.motion_tracking.set(value)) { status("The camera solve could not be accepted (invalid result)"); return true; }
  // A replaced track takes its channel animation (attach offset, Enabled) with it, as Delete Track does:
  // no orphaned track.<id>.* animation survives a re-run (review M4).
  if (!replaced.empty()) {
    std::vector<std::uint32_t> removed;
    for (const auto id : replaced) removed.push_back(id.handle());
    std::ranges::sort(removed);
    std::vector<Uuid> animation;
    for (const auto& track : candidate.base_animation_tracks())
      if (track.owner == tracker_)
        if (const auto channel = tracking_channel_of_address(track.property); channel && std::ranges::binary_search(removed, channel->first.handle()))
          animation.push_back(track.id);
    for (const auto id : animation)
      if (!candidate.delete_animation_track(id)) { status("The camera solve could not be accepted (track animation)"); return true; }
  }
  // A published outcome drives a Solved Camera (created once; later solves drive the same camera).
  bool created{};
  if (value.solve && camera_solve_published(value.solve->outcome) && solved_camera_of(candidate, tracker_).empty())
    if (const auto* board = candidate.owning_artboard(tracker_)) {
      const auto* root = candidate.find_artboard(board->id);
      CameraIntent lens;
      lens.orthographic_height = board->height;
      const CameraView framing{lens, {}, board->width, board->height};
      const double distance = framing.project({}).coefficients[4];
      lens.focus_distance = length_from_pixels(distance, LengthUnit::centimeters);
      TransformIntent transform;
      transform.spatial.enabled = true;
      transform.position = {board->width / 2, board->height / 2};
      transform.spatial.position_z = -distance;
      // The camera goes into the tracker's 3D Layer (made when the artboard has none), or stays at the
      // artboard's top level where that layer cannot hold it (locked, or not a rigid placement).
      const auto make = [&](Document& target, std::optional<Uuid> parent, std::size_t index) {
        const auto id = target.create_group({board->id, parent, index}, transform, "Solved Camera");
        if (id.empty()) return false;
        auto group = *target.find_group(id);
        group.camera = lens;
        if (!target.replace_group(id, std::move(group)) || !valid_camera_scene(target)) return false;
        auto tag = make_solved_camera_graph(target, id, tracker_);
        if (!tag) return false;
        auto graphs = target.object_of(id)->node_graphs;
        graphs.push_back(std::move(*tag));
        return target.replace_node_graphs(id, std::move(graphs));
      };
      {
        auto layered = candidate;
        const auto layer = ensure_tracker_layer_3d(layered, tracker_);
        const auto layer_world = layer.empty() ? std::nullopt : spatial_world(layered, layer);
        const auto* children = layer.empty() ? nullptr : layered.children_of(layer);
        if (layer_world && rigid(*layer_world) && children && !layered.effective_lock(layer, LockScope::hierarchy) &&
            make(layered, layer, children->size())) {
          candidate = std::move(layered);
          created = true;
        }
      }
      if (!created) created = make(candidate, std::nullopt, root ? root->children.size() : 0);
      if (!created) { status("The Solved Camera could not be created"); return true; }
    }
  const auto& t = snapshot.timing;
  camera_timing_ = {t.decode, t.track, t.detect, t.solve, t.frames, t.features};
  const bool refined = value.solve && value.solve->diagnostics.refined;
  const auto label = tracked ? "Camera Track" : refined ? "Refine Camera" : "Solve Camera";
  const auto accepted = editor_.structural_action(label, [&] { editor_.session_.document = std::move(candidate); return true; });
  if (!accepted.ok) { status(accepted.message); return true; }
  std::string text = tracked ? "Camera Track — " + count_text(snapshot.timing.frames, "frame", "frames") + ", " +
      count_text(snapshot.automatic ? snapshot.automatic->size() : 0, "automatic track", "automatic tracks") : std::string(refined ? "Refined" : "Solved");
  if (kept_linked) text += " · " + count_text(kept_linked, "linked automatic track kept", "linked automatic tracks kept");
  if (kept_corrected) text += " · " + count_text(kept_corrected, "corrected automatic track kept", "corrected automatic tracks kept");
  if (tracked) text += " · decode " + fixed(snapshot.timing.decode, 1) + " s, features " + fixed(snapshot.timing.track + snapshot.timing.detect, 1) + " s" +
                        (snapshot.timing.match > 0 ? ", matching " + fixed(snapshot.timing.match, 1) + " s" : std::string{});
  if (snapshot.solve) {
    text += (tracked ? ", solve " : " in ") + fixed(snapshot.timing.solve, 1) + " s · " + camera_solve_summary(*value.solve);
    if (const auto unsolved = camera_solve_unsolved_text(*value.solve, frame_label); !unsolved.empty()) text += " · " + unsolved;
    if (const auto warning = camera_solve_warning(*value.solve, frame_label); !warning.empty()) text += " · " + warning;
  }
  if (created) text += " · Solved Camera created (make it the output camera to see 3-D artwork through it)";
  else if (const auto hint = lens_link_hint(tracker_); !hint.empty()) text += " · " + hint;
  if (!snapshot.error.empty()) text += " · " + snapshot.error;
  status(std::move(text));
  return true;
}

ActionResult TrackingCommands::set_solve_settings(Uuid tracker_id, const CameraSolveSettings& settings) {
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  return set_solve_settings(tracker_id, settings, tracker->auto_masks);
}

ActionResult TrackingCommands::set_solve_settings(Uuid tracker_id, const CameraSolveSettings& settings, TrackingAutoMasks auto_masks) {
  if (!valid_camera_solve_settings(settings)) return {false, "Invalid camera solve settings"};
  if (tracking_auto_masks_name(auto_masks).empty()) return {false, "Invalid Auto Masks mode"};
  if (camera_job_ && tracker_ == tracker_id) return {false, "Camera Track is running; Stop it first"};
  const auto* tracker = editor_.session_.document.motion_tracking.find(tracker_id);
  if (!tracker) return {false, "Select a Motion Tracker"};
  if (editor_.session_.document.effective_lock(tracker_id, LockScope::full_branch)) return {false, "Motion Tracker is locked"};
  if (tracker->solve_settings == settings && tracker->auto_masks == auto_masks) return {true, {}};
  auto value = *tracker; value.solve_settings = settings; value.auto_masks = auto_masks;
  // A job setting (also edited by the Features scrub field): one undo step, or the open edit transaction's.
  auto candidate = editor_.session_.document;
  if (!candidate.motion_tracking.set(std::move(value))) return {false, "Invalid camera solve settings"};
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Camera Solve Settings", before);
  return {true, {}};
}

std::string TrackingCommands::lens_link_hint(Uuid tracker_id) const {
  // A solved lens the tracker's Solved Camera cannot pass on (made before the lens sockets).
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve || !tracking_lens_active(tracker->solve->lens)) return {};
  const auto camera = solved_camera_of(document, tracker_id);
  return camera.empty() || solved_camera_drives_lens(document, camera) ? std::string{} : std::string(kSolvedCameraLensHint);
}

std::string TrackingCommands::solve_status(Uuid tracker_id) const {
  if ((camera_job_ || dense_running()) && tracker_ == tracker_id) return progress_->message;
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (tracker && !tracker->solve && tracker->stale_solve) return std::string(kStaleSolveMessage);
  if (!tracker || !tracker->solve) return {};
  auto summary = camera_solve_summary(*tracker->solve);
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker->owner));
  const auto label = source_frame_label(*tracker, image);
  if (const auto unsolved = camera_solve_unsolved_text(*tracker->solve, label); !unsolved.empty()) summary += " · " + unsolved;
  if (const auto warning = camera_solve_warning(*tracker->solve, label); !warning.empty()) summary += " · " + warning;
  if (const auto hint = lens_link_hint(tracker_id); !hint.empty()) summary += " · " + hint;
  return solve_inputs_digest(tracker_id) == tracker->solve->inputs ? summary : "Outdated (tracks or solve settings changed; Solve again) · " + summary;
}

std::uint64_t TrackingCommands::solve_inputs_digest(Uuid tracker_id) const {
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return 0;
  // Outdated: what the solve read changed since (memoized per document state: its session and
  // restore generations and mutation revision, review m5; unchanged tracks' samples are not
  // re-hashed, review m6).
  auto& memo = solve_inputs_[tracker_id];
  const auto session = editor_.session.document_session_generation(), restore = editor_.session.document_restore_generation();
  const auto revision = document.mutation_revision();
  if (memo.session != session || memo.restore != restore || memo.revision != revision || memo.digest == 0) {
    const auto keyed = exclusion(tracker_id);
    memo.digest = camera_solve_inputs_digest(*tracker, keyed.get(), &memo.samples);
    memo.session = session; memo.restore = restore; memo.revision = revision;
  }
  return memo.digest;
}

Uuid TrackingCommands::solved_camera(Uuid tracker) const { return solved_camera_of(editor_.session_.document, tracker); }
} // namespace vecto::core
