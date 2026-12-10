#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>

namespace vecto::core {
std::optional<SourcePlate> displayed_source_plate(const EvaluatedScene& scene, const Uuid& footage) noexcept {
  for (const auto& item : scene.items) {
    if (item.owner != footage) continue;
    if (item.image_pixels) {
      if (item.image_pixels->source_frame) return SourcePlate{*item.image_pixels->source_frame, tracking_image_domain(*item.image_pixels)};
    } else if (item.image_plate) return *item.image_plate;
  }
  return std::nullopt;
}
std::optional<SourceFrameId> displayed_source_frame(const EvaluatedScene& scene, const Uuid& footage) noexcept {
  const auto plate = displayed_source_plate(scene, footage);
  return plate ? std::optional{plate->frame} : std::nullopt;
}
void displayed_tracking_markers(const Document& document, const EvaluatedScene& scene, const TrackingProgress& progress,
    const MotionTrackerIntent& tracker, std::vector<TrackingMarkerView>& out, const TrackingExclusion* exclusion,
    const TrackingAnalysisInputs* inputs) {
  out.clear();
  if (tracker.points.empty() || !document.effective_visibility(tracker.owner)) return;
  const auto footage = document.motion_tracking.footage(tracker.owner);
  const auto* image = document.raster.find_image(footage);
  if (!image || !document.effective_visibility(footage) || !tracker.source.width || !tracker.source.height) return;
  const auto shown = displayed_source_frame(scene, footage);
  if (!shown || image->digest != tracker.source.digest) return;
  const auto validity = tracking_validity(tracker, image);
  const auto* table = tracker.frames.get();
  // One frame lookup per tracker; each track then checks its few runs.
  const auto ref = table && validity != TrackingValidity::invalid ? table->at_time(shown->seconds()) : std::nullopt;
  const TrackingLiveFrame* live{};
  if (progress.running && progress.tracker == tracker.owner)
    for (auto at = progress.recent.rbegin(); at != progress.recent.rend(); ++at)
      if ((*at)->frame == *shown) { live = at->get(); break; }
  out.reserve(tracker.points.size());
  for (const auto& point : tracker.points) {
    // A trimmed sequence can retain PTS identity but change its clip-time origin.
    // Never draw observations shifted by that origin against a different plate.
    if (shown->origin_pts != point.seed_frame.origin_pts) continue;
    TrackingMarkerView view{point.id, point.seed, point.pattern, point.search, point.attach};
    view.surface = point.surface;
    // `document` is sampled at the displayed time. Changed footage dims the markers (never "older").
    view.disabled = !point.enabled || (point.samples && validity == TrackingValidity::outdated); view.locked = point.locked;
    const auto* keyed = exclusion ? exclusion->times(point.id) : nullptr;
    const TrackingLiveSample* sample{};
    if (live) if (const auto lane = progress.lanes.find(point.id); lane != progress.lanes.end()) {
      const auto at = std::ranges::lower_bound(live->samples, lane->second, {}, &TrackingLiveSample::lane);
      if (at != live->samples.end() && at->lane == lane->second) sample = &*at;
    }
    const auto anchor = sample ? point.anchors.end() : std::ranges::find(point.anchors, *shown, &TrackingAnchor::frame);
    if (sample) {
      view.position = sample->position; view.lost = !sample->valid && !sample->excluded; view.excluded = sample->excluded;
      if (point.surface) {
        const auto lane = progress.lanes.find(point.id)->second;
        const auto at = std::ranges::lower_bound(live->corners, lane, {}, &TrackingLiveCorners::lane);
        if (at == live->corners.end() || at->lane != lane) continue;
        view.corners = at->corners;
      }
    } else if (anchor != point.anchors.end()) { view.position = anchor->position; view.corners = anchor->corners; } // authoritative on its own frame
    else if (point.samples && table && validity != TrackingValidity::invalid) {
      const auto marker = tracking_marker_at(*point.samples, ref, shown->pts);
      if (!marker) continue;
      const auto& found = *marker->sample;
      view.position = {found.x, found.y}; view.excluded = found.excluded(); view.lost = !found.valid() && !view.excluded;
      if (point.surface) {
        const auto frame = table->frame(marker->frame);
        const auto corners = frame ? tracking_corners_at(*point.samples, marker->frame, frame->pts) : std::nullopt;
        if (!corners) continue;
        view.corners = *corners;
      }
      if (!marker->held && found.valid() && tracking_may_be_older(point, inputs)) {
        TrackObservation o; o.frame.pts = shown->pts; o.backward = found.backward();
        view.older = tracking_older(point, o, keyed, inputs); // still valid, tracked before a later key (or other masks/lens)
      }
    } else if (*shown != point.seed_frame) continue;
    // The consumers' rule: Enabled off on this frame reads as excluded, whatever was stored.
    if (!view.excluded && tracking_excluded(point, keyed, *shown)) { view.excluded = true; view.lost = view.older = false; }
    out.push_back(view);
  }
}
std::optional<TrackingMarkerView> displayed_tracking_marker(const Document& document, const EvaluatedScene& scene,
    const TrackingProgress& progress, const MotionTrackerIntent& tracker, Uuid track, const TrackingExclusion* exclusion,
    const TrackingAnalysisInputs* inputs) {
  std::vector<TrackingMarkerView> views;
  displayed_tracking_markers(document, scene, progress, tracker, views, exclusion, inputs);
  const auto at = std::ranges::find(views, track, &TrackingMarkerView::id);
  return at == views.end() ? std::nullopt : std::optional{*at};
}
namespace {
std::string count_text(std::size_t count, const char* one, const char* many) {
  return std::to_string(count) + " " + (count == 1 ? one : many);
}
} // namespace
std::string TrackingCommands::status_text(Uuid tracker_id) const {
  if (!available()) return unavailable_reason();
  const auto& document = editor_.session_.document;
  const auto* tracker = document.motion_tracking.find(tracker_id);
  if (!tracker) return {};
  const auto* image = document.raster.find_image(document.motion_tracking.footage(tracker_id));
  if (!image) return "No footage — place this tracker inside a video";
  if (!tracker->points.empty() && image->digest != tracker->source.digest) return "Different footage — restore this tracker's original video";
  const bool own = progress_->tracker == tracker_id;
  if (own && progress_->running) {
    const auto tracks = progress_->tracks.size() > 1 ? " · " + count_text(progress_->tracks.size(), "track", "tracks") : std::string{};
    return progress_->message + " — " + std::to_string(progress_->completed) + " source frames" + tracks;
  }
  const bool current = own && progress_->document == document.id() && progress_->revision == document.mutation_revision();
  const auto message = current ? progress_->message : std::string{};
  if (!tracker->solve && tracker->stale_solve && message.empty()) return std::string(kStaleSolveMessage);
  if (tracker->points.empty()) return message.empty() ? "Point Track — click a feature on the footage" : message;
  // Scope: the selected tracks, else all.
  std::vector<const PointTrackIntent*> scope;
  for (const auto& point : tracker->points) if (track_selected(tracker_id, point.id)) scope.push_back(&point);
  if (scope.empty()) for (const auto& point : tracker->points) scope.push_back(&point);
  const auto validity = tracker->frames ? tracking_validity(*tracker, image) : TrackingValidity::valid;
  if (scope.size() == 1) {
    const auto& point = *scope.front();
    if (!point.samples) return message.empty() ? (point.is_surface() ? "Surface ready — Track forward or step" : "Point ready — Track forward or step") : message;
    if (!point.samples->diagnostic.empty()) return point.samples->diagnostic;
    if (validity == TrackingValidity::pending) return "Loading footage…";
    if (validity != TrackingValidity::valid) return point.is_surface() ? "Footage changed — pick the surface again" : "Footage changed — place the point again";
    const auto& facts = track_facts(*tracker, point);
    if (const auto older = facts.older) {
      // Literal wording per cause; the frames stay valid until Retrack re-produces them.
      const auto frames = [](std::size_t n) { return std::to_string(n) + (n == 1 ? " frame" : " frames"); };
      std::string update;
      if (const auto keyed = older - facts.older_masks - facts.older_lens)
        update = frames(keyed) + " tracked before a later key";
      if (facts.older_masks) update += (update.empty() ? "" : " · ") + frames(facts.older_masks) + " older than mask edit";
      if (facts.older_lens) update += (update.empty() ? "" : " · ") + frames(facts.older_lens) + " older than lens edit";
      update += facts.older_masks || facts.older_lens ? " — still valid; Retrack to update them" :
          " — still valid; Retrack, or track from the key, to update them";
      return message.empty() ? update : message + " · " + update;
    }
    if (!message.empty()) return message;
    return point.name + " — " + std::to_string(facts.summary.valid) + " frames tracked" + (facts.summary.lost() ? " · lost" : "");
  }
  if (validity == TrackingValidity::pending) return "Loading footage…";
  if (validity != TrackingValidity::valid) return "Footage changed — place the points again";
  std::size_t lost{}, older{}, masked{}, lensed{}, untracked{}, disabled{}, locked{};
  for (const auto* point : scope) {
    if (!point->enabled) ++disabled;
    if (point->locked) ++locked;
    if (!point->samples) { ++untracked; continue; }
    // Counts under the Enabled rule, memoized per track (no per-refresh decoding).
    const auto& facts = track_facts(*tracker, *point);
    if (facts.summary.lost()) ++lost;
    if (facts.older > facts.older_masks + facts.older_lens) ++older;
    if (facts.older_masks) ++masked;
    if (facts.older_lens) ++lensed;
  }
  auto summary = count_text(scope.size(), "track", "tracks");
  if (lost) summary += " · " + std::to_string(lost) + " lost";
  if (older) summary += " · " + std::to_string(older) + " older than a key";
  if (masked) summary += " · " + std::to_string(masked) + " older than mask edit";
  if (lensed) summary += " · " + std::to_string(lensed) + " older than lens edit";
  if (untracked) summary += " · " + std::to_string(untracked) + " not tracked";
  if (disabled) summary += " · " + std::to_string(disabled) + " disabled";
  if (locked) summary += " · " + std::to_string(locked) + " locked";
  return message.empty() ? summary : message + " · " + summary;
}
} // namespace vecto::core
