#include "tracking_lanes.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
bool within(const SourceFrameId& frame, double time) noexcept {
  return time >= frame.seconds() - 1e-7 && time < frame.end_seconds() - 1e-7;
}
// Whether the lane's pass has reached `time` on `frame` (the frame shows it or lies beyond it).
bool reached(const TrackingLane& lane, const SourceFrameId& frame, double time) noexcept {
  return lane.direction > 0 ? frame.end_seconds() > time + 1e-7 : frame.seconds() < time + 1e-7;
}
// Where `point` starts on the decoded start frame: its key or seed (the chain records the
// current keys), or a valid sample (continuing it re-produces it exactly and keeps that
// chain's provenance keys; a run in the other direction starts a new chain with the current
// keys, as the samples it produces follow the keys on their own side). None: not startable.
struct LaneStart final {
  Point position;
  std::optional<TrackObservation> sample;
  std::uint64_t keys{};
  bool turned{}; // continues a sample in the other direction: that sample keeps its own provenance
  std::array<Point, 4> corners{}; // a surface's corners there
};
std::optional<LaneStart> lane_start(const TrackingJobRequest& request, const PointTrackIntent& point, const SourceFrameId& frame,
    int direction) {
  const auto anchor = std::ranges::find(point.anchors, frame, &TrackingAnchor::frame);
  if (anchor != point.anchors.end()) return LaneStart{anchor->position, std::nullopt, point.input_revision, false, anchor->corners};
  // A surface starts only where its corners are known (a key or a sample).
  if (frame == point.seed_frame && !point.surface) return LaneStart{point.seed, std::nullopt, point.input_revision};
  if (point.samples && request.frames) {
    if (const auto ref = request.frames->locate(frame))
      if (const auto* sample = tracking_sample_at(*point.samples, *ref); sample && sample->valid()) {
        const auto* produced = tracking_provenance_at(point, frame.pts);
        const bool continues = sample->backward() == (direction < 0);
        const auto corners = tracking_corners_at(*point.samples, *ref, frame.pts);
        if (point.surface && !corners) return std::nullopt;
        const auto quad = corners.value_or(std::array<Point, 4>{});
        return LaneStart{sample->position(), TrackObservation{frame, sample->position(), sample->quality(), sample->error(), true,
            sample->backward(), false}, produced && continues ? produced->keys : point.input_revision, !continues, quad};
      }
  }
  return std::nullopt;
}
bool excluded_on(const TrackingLane& lane, const SourceFrameId& frame) noexcept {
  return lane.enabled && tracking_frame_excluded(*lane.enabled, frame);
}
// The relocalisation window after a loss or an exclusion: one second of source frames (<= 60).
std::size_t window_frames(const SourceFrameId& frame) noexcept {
  const auto duration = std::max(frame.end_seconds() - frame.seconds(), 1e-6);
  return std::clamp<std::size_t>(static_cast<std::size_t>(std::floor(kReacquireSeconds / duration + 1e-6)), 1, kReacquireFrames);
}
void remember(TrackingLane& lane, Point position) {
  if (lane.history_size == lane.history.size()) std::shift_left(lane.history.begin(), lane.history.end(), 1);
  else ++lane.history_size;
  lane.history[lane.history_size - 1] = position;
}
// The prediction during a gap, from the feature's motion before the loss: the two steps just
// before it are skipped (an incoming occluder drags the match first), the velocity is the
// mean motion over up to four steps before those.
void predict_from_history(TrackingLane& lane) {
  const auto n = lane.history_size;
  const auto last = lane.gap_begin - 1; // result index of the last valid sample
  if (n == 0) { lane.predict_base = lane.position; lane.predict_velocity = {}; lane.predict_index = last; return; }
  const auto guard = std::min<std::size_t>(2, n - 1);
  const auto steps = std::min<std::size_t>(4, n - 1 - guard);
  const auto& base = lane.history[n - 1 - guard];
  lane.predict_base = base; lane.predict_index = last - guard;
  if (!steps) { lane.predict_velocity = {}; return; }
  const auto& from = lane.history[n - 1 - guard - steps];
  lane.predict_velocity = {(base.x - from.x) / double(steps), (base.y - from.y) / double(steps)};
}
// Attempt schedule inside the window: every frame for the first kDenseAttempts frames after it
// opens (a short occlusion or fast motion usually ends there), then on the frames whose span
// holds a multiple of kSparsePeriod source seconds (a reappearing feature waits at most that
// long; the frames before it stay gap samples). Deterministic per lane (its own window and the
// frame's source time only); lanes recovering at once attempt on the same frames and share
// that frame's detection work.
constexpr std::size_t kDenseAttempts = 4;
constexpr double kSparsePeriod = .1;
bool attempt_due(std::size_t offset, const SourceFrameId& frame) noexcept {
  if (offset < kDenseAttempts) return true;
  const auto first = std::ceil(frame.seconds() / kSparsePeriod - 1e-9);
  return first * kSparsePeriod < frame.end_seconds() - 1e-9;
}
// A bounded lane ends after its last frame: a loss still being relocalised stays lost (an
// excluded lane just ends).
void finish(TrackingLane& lane) {
  if (lane.state == TrackingLane::State::recovering) give_up_tracking_lane(lane);
  lane.state = TrackingLane::State::done;
}
// A lane meeting its next manual anchor ends there. A loss still being relocalised is a gap
// the anchor closes: its lost frames stay excluded samples, so old samples between the loss
// and the anchor are never kept (nor revalidated) and the track is not lost.
void end_at_anchor(TrackingLane& lane) {
  if (lane.state == TrackingLane::State::recovering) {
    lane.keyframe.reset(); lane.loss_pixels.reset(); lane.lost_frame.reset(); lane.fresh_loss = false;
  }
  lane.state = TrackingLane::State::done;
}
} // namespace
void give_up_tracking_lane(TrackingLane& lane) {
  if (lane.state == TrackingLane::State::excluded) { lane.keyframe.reset(); lane.state = TrackingLane::State::done; return; }
  if (lane.state != TrackingLane::State::recovering) return;
  lane.result.resize(lane.gap_begin + 1);
  std::erase_if(lane.spans, [&](const auto& span) { return std::get<0>(span) > lane.gap_begin; });
  lane.keyframe.reset(); lane.lost = true; lane.state = TrackingLane::State::done;
}
void activate_tracking_lanes(std::span<TrackingLane* const> lanes, const TrackingJobRequest& request, MotionAnalyzer& analyzer,
    const ImagePixels& image, std::stop_token stop) {
  const auto& frame = *image.source_frame;
  for (auto* lane : lanes) {
    if (lane->state != TrackingLane::State::pending || !within(frame, lane->start)) continue;
    const auto& point = lane->track->point;
    if (within(point.seed_frame, lane->start) && frame != point.seed_frame)
      throw std::runtime_error("Decoded seed frame does not match its source identity");
    const auto start = lane_start(request, point, frame, lane->direction);
    // The commands start only startable tracks; a stale one, or one whose Enabled is off on its
    // start frame, is skipped.
    if (!start || excluded_on(*lane, frame)) { lane->state = TrackingLane::State::done; continue; }
    lane->position = start->position; lane->keys = start->keys; lane->pattern = point.pattern; lane->search = point.search;
    // The first run after a placement sizes the pattern from the exact start frame
    // (the displayed frame may be GPU-only); acceptance stores the region.
    if (lane->track->resolve_region) {
      lane->region = analyzer.suggest_region(image, lane->position);
      lane->pattern = lane->region->pattern; lane->search = lane->region->search;
    }
    lane->corners = start->corners;
    push_lane_result(*lane, start->sample.value_or(TrackObservation{frame, lane->position, 1, 0, true, lane->direction < 0, false}), lane->corners);
    lane->spans.emplace_back(start->turned ? 1 : 0, frame.pts, false);
    lane->history_size = 0; remember(*lane, lane->position);
    lane->state = TrackingLane::State::active;
    // A surface continuing a tracked sample tracks against the key behind it, never its own frame.
    if (point.surface && start->sample) lane->surface_key = tracking_surface_key(point, frame, lane->direction);
    if (point.surface && !start_surface_lane(*lane, analyzer, image, request, stop)) {
      // Nothing to track against: the start sample stays, the lane is lost there.
      lane->loss = AnalysisLoss::texture; lane->lost = true; lane->fresh_loss = true; lane->state = TrackingLane::State::done;
    }
  }
}
bool step_tracking_lanes(std::span<TrackingLane* const> lanes, MotionAnalyzer& analyzer, const ImagePixels& previous,
    const std::shared_ptr<const ImagePixels>& next, std::stop_token stop, bool keep_loss_pixels) {
  const auto& frame = *next->source_frame;
  std::vector<AnalysisPoint> points;
  std::vector<TrackingLane*> running, recovering, fresh, idle, entering;
  std::vector<AnalysisPoint> keyframe_points; // lanes entering an exclusion: their last valid frame's keyframe
  std::vector<std::pair<TrackingLane*, const TrackingAnchor*>> anchored;
  std::vector<TrackingLane*> surfaces;
  // A recovering lane on this frame: attempt when its window is open and the schedule is due,
  // otherwise hold the gap; the window ends after `window` frames.
  const auto schedule = [&](TrackingLane* lane) {
    if (!lane->window_open && lane->track->attempt_from && reached(*lane, frame, *lane->track->attempt_from)) {
      lane->window_open = true; lane->elapsed = 0;
    }
    if (lane->window_open && lane->elapsed >= lane->window) { give_up_tracking_lane(*lane); return; }
    const bool due = lane->window_open && attempt_due(lane->elapsed, frame);
    if (lane->window_open) ++lane->elapsed;
    (due ? recovering : idle).push_back(lane);
  };
  for (auto* lane : lanes) {
    if (!lane->running()) continue;
    // A bounded lane ends once it re-produced its last frame.
    if (lane->last_pts) {
      const auto at = lane->result.back().frame.pts;
      if (lane->direction > 0 ? at >= *lane->last_pts : at <= *lane->last_pts) { finish(*lane); continue; }
    }
    // Each lane finishes at its next manual anchor using the authored position, never
    // tracking through or overwriting the anchor with an optical-flow estimate.
    const auto& anchors = lane->track->point.anchors;
    const auto boundary = std::ranges::find_if(anchors, [&](const auto& a) {
      return lane->direction > 0 ? a.frame.seconds() > lane->start && a.frame.seconds() <= frame.seconds() :
          a.frame.seconds() < lane->start && a.frame.seconds() >= frame.seconds();
    });
    if (boundary != anchors.end()) {
      end_at_anchor(*lane);
      if (boundary->frame == frame) anchored.emplace_back(lane, &*boundary);
      continue;
    }
    // Key Smooth lanes re-track only the frames that lead into their key.
    if (lane->track->blend && lane->result.size() >= static_cast<std::size_t>(lane->track->blend)) { lane->state = TrackingLane::State::done; continue; }
    if (excluded_on(*lane, frame)) {
      // Enabled is off: an excluded sample held at the last position, no analysis. A tracked lane
      // keeps the last valid frame as the keyframe to relocalise from when Enabled turns on.
      if (lane->track->blend) { lane->state = TrackingLane::State::done; continue; }
      // A surface keeps its own state (key template and homography) instead of a keyframe, with
      // the last valid frame's region crop for the feature step of its relocalisation.
      if (lane->state == TrackingLane::State::active && lane->track->point.is_surface() && lane->surface)
        lane->surface = analyzer.surface_hold(lane->surface, previous);
      if (lane->state == TrackingLane::State::active && !lane->track->point.is_surface()) {
        lane->gap_begin = lane->result.size(); lane->keyframe_pts = previous.source_frame->pts;
        predict_from_history(*lane);
        keyframe_points.push_back({lane->position, lane->pattern, lane->search, {}});
        entering.push_back(lane);
      }
      lane->state = TrackingLane::State::excluded; lane->fresh_loss = false;
      push_lane_result(*lane, {frame, lane->position, 0, 0, false, lane->direction < 0, true}, lane->corners);
      continue;
    }
    if (lane->state == TrackingLane::State::excluded && lane->track->point.is_surface()) {
      // Enabled is on again: the surface relocalises from its held homography on this frame.
      lane->state = TrackingLane::State::active; lane->relocalise = true;
    }
    if (lane->state == TrackingLane::State::excluded) {
      // Enabled is on again: relocalise from the keyframe within the window, else stay lost.
      lane->state = TrackingLane::State::recovering; lane->gap_begin = lane->result.size();
      lane->window_open = true; lane->elapsed = 0; lane->window = window_frames(frame);
      if (!lane->keyframe) {
        lane->result.push_back({frame, lane->position, 0, 0, false, lane->direction < 0});
        give_up_tracking_lane(*lane);
        continue;
      }
    }
    if (lane->state == TrackingLane::State::active && lane->track->point.is_surface()) surfaces.push_back(lane);
    else if (lane->state == TrackingLane::State::active) {
      points.push_back({lane->position, lane->pattern, lane->search, lane->reference});
      running.push_back(lane);
    } else schedule(lane);
  }
  bool sampled{};
  // Lanes recovering from earlier losses relocalise in the same parallel batch as this frame's
  // tracking (they need nothing from it); lanes lost on this frame follow, sharing its features.
  const auto request_of = [](const TrackingLane& lane) {
    // The frame's result index: the fresh loss's own sample, or the next one.
    const auto index = lane.result.size() - (lane.fresh_loss ? 1 : 0);
    const auto frames = double(index - lane.predict_index);
    const Point predicted{lane.predict_base.x + lane.predict_velocity.x * frames, lane.predict_base.y + lane.predict_velocity.y * frames};
    return AnalysisReacquire{lane.keyframe, predicted, lane.search, std::hypot(lane.predict_velocity.x, lane.predict_velocity.y) * frames};
  };
  const auto relocalised = [&](TrackingLane& lane, const AnalysisMatch& match) {
    if (!match.valid) { idle.push_back(&lane); return; }
    const TrackObservation found{frame, match.position, std::clamp(match.quality, 0.f, 1.f),
        std::isfinite(match.error) ? std::max(match.error, 0.f) : 0.f, true, lane.direction < 0};
    // Recovered on the frame it was lost on: fast motion, not a loss.
    if (lane.fresh_loss) lane.result.back() = found; else lane.result.push_back(found);
    lane.spans.emplace_back(lane.result.size() - 1, lane.keyframe_pts, true);
    lane.position = match.position; lane.reference = match.reference;
    lane.history_size = 0; remember(lane, lane.position);
    lane.keyframe.reset(); lane.loss_pixels.reset(); lane.lost_frame.reset();
    lane.state = TrackingLane::State::active; lane.fresh_loss = false; ++lane.reacquired; ++lane.tracked;
  };
  std::vector<AnalysisReacquire> requests;
  requests.reserve(recovering.size());
  for (const auto* lane : recovering) requests.push_back(request_of(*lane));
  std::shared_ptr<AnalysisFrameFeatures> features;
  std::vector<AnalysisPoint> fresh_points;
  if (!points.empty() || !requests.empty()) {
    auto batch = analyzer.track_and_reacquire(previous, *next, points, requests, stop);
    if (stop.stop_requested()) return false;
    features = std::move(batch.features);
    for (std::size_t k = 0; k < running.size(); ++k) {
      auto& lane = *running[k];
      const auto& match = batch.tracked.at(k);
      if (match.valid) {
        lane.position = match.position; lane.reference = match.reference; ++lane.tracked;
        remember(lane, lane.position);
      }
      // A loss can have no forward-backward error at all (the reverse match failed): keep it finite.
      const auto error = std::isfinite(match.error) && match.error >= 0 ? match.error : std::numeric_limits<float>::max();
      const auto quality = std::isfinite(match.quality) ? std::clamp(match.quality, 0.f, 1.f) : 0.f;
      lane.result.push_back({frame, lane.position, quality, error, match.valid, lane.direction < 0});
      if (match.valid) continue;
      // A Key Smooth lane ends at its first loss (nothing beyond it is blended).
      if (lane.track->blend) { lane.state = TrackingLane::State::done; continue; }
      // Lost: relocalise from the last valid frame (`previous`) on this frame and the
      // following ones within the window, before the lane counts as lost. Track again on a
      // held loss opens the window on the playhead frame instead (`attempt_from`).
      lane.loss = match.loss; lane.state = TrackingLane::State::recovering; lane.fresh_loss = true;
      lane.gap_begin = lane.result.size() - 1; lane.elapsed = 0; lane.keyframe_pts = previous.source_frame->pts;
      lane.window_open = !lane.track->attempt_from || reached(lane, frame, *lane.track->attempt_from);
      lane.window = window_frames(frame);
      predict_from_history(lane);
      if (keep_loss_pixels) lane.loss_pixels = next;
      fresh_points.push_back({lane.position, lane.pattern, lane.search, {}});
      fresh.push_back(&lane);
    }
    for (std::size_t k = 0; k < recovering.size(); ++k) relocalised(*recovering[k], batch.reacquired.at(k));
    sampled = true;
  }
  if (!surfaces.empty()) {
    step_surface_lanes(surfaces, analyzer, previous, next, stop, keep_loss_pixels);
    if (stop.stop_requested()) return false;
    sampled = true;
  }
  if (!entering.empty()) {
    // Keyframes admit in lane order (deterministic, as for losses).
    const auto keys = analyzer.keyframes(previous, keyframe_points);
    for (std::size_t j = 0; j < entering.size(); ++j) entering[j]->keyframe = j < keys.size() ? keys[j].keyframe : nullptr;
  }
  if (!fresh.empty()) {
    const auto keys = analyzer.keyframes(previous, fresh_points);
    std::vector<TrackingLane*> due;
    requests.clear();
    for (std::size_t j = 0; j < fresh.size(); ++j) {
      auto& lane = *fresh[j];
      lane.keyframe = j < keys.size() ? keys[j].keyframe : nullptr;
      if (!lane.keyframe) {
        // Too little distinctive detail, or the keyframe budget is full: stays lost.
        if (j < keys.size() && keys[j].budget) lane.loss = AnalysisLoss::budget;
        give_up_tracking_lane(lane);
        continue;
      }
      const bool attempt = lane.window_open && attempt_due(lane.elapsed, frame);
      if (lane.window_open) ++lane.elapsed;
      if (attempt) { due.push_back(&lane); requests.push_back(request_of(lane)); } // otherwise its lost KLT sample holds this frame
    }
    if (!requests.empty()) {
      const auto matches = analyzer.reacquire(*next, requests, stop, &features);
      if (stop.stop_requested()) return false;
      for (std::size_t k = 0; k < due.size(); ++k) relocalised(*due[k], matches.at(k));
    }
  }
  // Occlusion gap: an excluded (lost) sample held at the last valid position (a fresh loss
  // already holds its lost KLT sample).
  for (auto* lane : idle)
    if (!lane->fresh_loss && lane->state == TrackingLane::State::recovering) {
      lane->result.push_back({frame, lane->position, 0, 0, false, lane->direction < 0});
      sampled = true;
    }
  for (const auto& [lane, key] : anchored) push_lane_result(*lane, {frame, key->position, 1, 0, true, lane->direction < 0, false}, key->corners);
  const bool excluded = std::ranges::any_of(lanes, [&](const TrackingLane* lane) {
    return lane->state == TrackingLane::State::excluded && lane->result.back().frame == frame; });
  return sampled || excluded || !anchored.empty();
}
void narrow_tracking_lanes(std::span<TrackingLane> lanes) {
  for (auto& lane : lanes) {
    if (lane.direction > 0 || lane.track->blend || !lane.last_pts || lane.state != TrackingLane::State::pending) continue;
    const auto id = lane.track->point.id;
    // The latest valid sample a forward lane of this track re-produced between this lane's
    // last frame and its start, and the sample that followed it there.
    std::optional<TrackObservation> valid, after;
    for (const auto& other : lanes) {
      if (other.direction < 0 || other.track->blend || other.track->point.id != id || other.start >= lane.start) continue;
      for (std::size_t i = 0; i < other.result.size(); ++i) {
        const auto& o = other.result[i];
        if (!o.valid || o.frame.pts < *lane.last_pts || o.frame.seconds() >= lane.start - 1e-7) continue;
        if (valid && o.frame.pts <= valid->frame.pts) continue;
        valid = o;
        after.reset();
        if (i + 1 < other.result.size() && other.result[i + 1].frame.seconds() < lane.start - 1e-7) after = other.result[i + 1];
      }
    }
    if (!valid) continue;
    if (!after) lane.state = TrackingLane::State::done; // the forward lane re-produced the whole interval
    else lane.last_pts = std::max(*lane.last_pts, after->frame.pts);
  }
}
std::vector<TrackingProvenance> tracking_lane_provenance(const TrackingLane& lane) {
  std::vector<TrackingProvenance> result;
  for (std::size_t s = 0; s < lane.spans.size(); ++s) {
    const auto first = std::get<0>(lane.spans[s]);
    const auto end = s + 1 < lane.spans.size() ? std::get<0>(lane.spans[s + 1]) : lane.result.size();
    if (first >= end || end > lane.result.size()) continue;
    std::int64_t begin = std::numeric_limits<std::int64_t>::max(), finish = std::numeric_limits<std::int64_t>::min();
    for (std::size_t i = first; i < end; ++i) {
      begin = std::min(begin, lane.result[i].frame.pts); finish = std::max(finish, lane.result[i].frame.end_pts);
    }
    // A reacquired span starts (in lane order) on the frame it was relocalised on.
    const bool reacquired = std::get<2>(lane.spans[s]);
    result.push_back({begin, finish, lane.pattern, lane.search, std::get<1>(lane.spans[s]), reacquired, lane.keys,
        lane.track->point.key_smooth, reacquired ? lane.result[first].frame.pts : 0});
  }
  std::ranges::sort(result, {}, &TrackingProvenance::begin_pts);
  return result;
}
} // namespace vecto::core
