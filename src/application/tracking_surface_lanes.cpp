#include "tracking_lanes.hpp"
#include "vecto/platform/environment.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/video_intent.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace vecto::core {
std::shared_ptr<const AnalysisSurfaceState> TrackingSurfaceKeys::find(const Key& key) {
  std::lock_guard lock(mutex_);
  const auto at = std::ranges::find(entries_, key, &std::pair<Key, std::shared_ptr<const AnalysisSurfaceState>>::first);
  if (at == entries_.end()) return {};
  std::rotate(at, std::next(at), entries_.end()); // most recently used last
  return entries_.back().second;
}
void TrackingSurfaceKeys::store(Key key, std::shared_ptr<const AnalysisSurfaceState> state) {
  if (!state) return;
  std::lock_guard lock(mutex_);
  std::erase_if(entries_, [&](const auto& entry) { return entry.first == key; });
  if (entries_.size() >= kTrackingSurfaceKeyCache) entries_.erase(entries_.begin());
  entries_.emplace_back(std::move(key), std::move(state));
}
std::size_t TrackingSurfaceKeys::size() const { std::lock_guard lock(mutex_); return entries_.size(); }
const TrackingAnchor* tracking_surface_key(const PointTrackIntent& point, const SourceFrameId& frame, int direction) noexcept {
  const TrackingAnchor *behind{}, *other{};
  const auto distance = [&](const TrackingAnchor& a) { return std::abs(a.frame.seconds() - frame.seconds()); };
  for (const auto& anchor : point.anchors) {
    if (anchor.frame == frame) continue;
    const bool is_behind = direction > 0 ? anchor.frame.seconds() < frame.seconds() : anchor.frame.seconds() > frame.seconds();
    auto& best = is_behind ? behind : other;
    if (!best || distance(anchor) < distance(*best)) best = &anchor;
  }
  return behind ? behind : other;
}
namespace {
// The key's state: from the request's cache, else built on `image` (the key's own frame).
std::shared_ptr<const AnalysisSurfaceState> key_state(const TrackingLane& lane, MotionAnalyzer& analyzer, const TrackingJobRequest& request,
    const TrackingSurfaceKeys::Key& key, const ImagePixels& image) {
  auto state = request.surface_keys ? request.surface_keys->find(key) : nullptr;
  if (state) return state;
  state = analyzer.surface_key(image, {key.corners, *lane.track->point.surface, true});
  if (request.surface_keys) request.surface_keys->store(key, state);
  return state;
}
} // namespace
bool start_surface_lane(TrackingLane& lane, MotionAnalyzer& analyzer, const ImagePixels& image, const TrackingJobRequest& request,
    std::stop_token stop) {
  const auto& point = lane.track->point;
  lane.relocalise = false;
  const auto* key = lane.surface_key;
  if (!key) {
    // On a key: its template from this frame. A sample of a track with no key at all is its own
    // reference (the only case a surface run tracks against a frame that is not a key).
    const bool on_key = std::ranges::any_of(point.anchors, [&](const TrackingAnchor& a) { return a.frame == *image.source_frame; });
    lane.surface = on_key ? key_state(lane, analyzer, request, {point.id, request.source, *image.source_frame, lane.corners, *point.surface, request.inputs}, image) :
        analyzer.surface_key(image, {lane.corners, *point.surface, true});
    return lane.surface != nullptr;
  }
  // From a tracked sample: track against the key behind it, initialised from H(sample) H(key)^-1.
  const TrackingSurfaceKeys::Key cache_key{point.id, request.source, key->frame, key->corners, *point.surface, request.inputs};
  auto state = request.surface_keys ? request.surface_keys->find(cache_key) : nullptr;
  if (!state) {
    // Not cached: decode the key's own frame once (one seek) through the run's exact analysis reader.
    static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
    const auto began = std::chrono::steady_clock::now();
    auto reader = request.reader_source ? request.reader_source->make_job_reader(stop) : nullptr;
    const auto pixels = reader ? reader->frame(key->frame.seconds()) : nullptr;
    if (stop.stop_requested()) return false;
    if (!pixels || !pixels->source_frame || *pixels->source_frame != key->frame || pixels->width != image.width || pixels->height != image.height)
      throw std::runtime_error("The surface key's frame could not be decoded exactly");
    state = key_state(lane, analyzer, request, cache_key, *pixels);
    if (profile)
      std::fprintf(stderr, "surface key decode: %.3f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
  }
  lane.surface = state ? analyzer.surface_resume(state, lane.corners, image) : nullptr;
  return lane.surface != nullptr;
}
void step_surface_lanes(std::span<TrackingLane* const> lanes, MotionAnalyzer& analyzer, const ImagePixels& previous,
    const std::shared_ptr<const ImagePixels>& next, std::stop_token stop, bool keep_loss_pixels) {
  const auto& frame = *next->source_frame;
  std::vector<AnalysisSurfaceStep> steps;
  steps.reserve(lanes.size());
  for (const auto* lane : lanes) steps.push_back({lane->surface, lane->relocalise});
  const auto matches = analyzer.track_surfaces(previous, *next, steps, stop);
  if (stop.stop_requested()) return;
  for (std::size_t k = 0; k < lanes.size(); ++k) {
    auto& lane = *lanes[k];
    const auto& match = matches.at(k);
    lane.relocalise = false;
    const auto error = std::isfinite(match.error) && match.error >= 0 ? match.error : std::numeric_limits<float>::max();
    const auto quality = std::isfinite(match.quality) ? std::clamp(match.quality, 0.f, 1.f) : 0.f;
    if (match.valid) {
      lane.corners = match.corners; lane.position = surface_centre(match.corners, lane.lens); lane.surface = match.state; ++lane.tracked;
      push_lane_result(lane, {frame, lane.position, quality, error, true, lane.direction < 0, false}, lane.corners);
      continue;
    }
    // Lost: the last valid corners are held on the lost frame and the lane ends (stop on loss);
    // a key placed after the loss starts the next run.
    push_lane_result(lane, {frame, lane.position, quality, error, false, lane.direction < 0, false}, lane.corners);
    lane.state = TrackingLane::State::done;
    if (lane.track->blend) continue; // a Key Smooth lead-in just ends at its first loss
    lane.loss = match.loss; lane.lost = true; lane.fresh_loss = true;
    if (keep_loss_pixels) lane.loss_pixels = next;
  }
}
} // namespace vecto::core
