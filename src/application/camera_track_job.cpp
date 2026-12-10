#include "camera_track_job.hpp"
#include "camera_track_features.hpp"
#include "camera_track_lens_prior.hpp"
#include "tracking_lane.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace vecto::core {
struct CameraTrackJob::State final {
  std::stop_source stop;
  mutable std::mutex mutex;
  CameraTrackSnapshot snapshot;
};

CameraSolveProblem camera_solve_problem(const MotionTrackerIntent& tracker, const TrackingExclusion* keyed, std::int64_t first_pts,
                                        std::int64_t last_pts, std::vector<std::int64_t>& pts) {
  CameraSolveProblem problem;
  problem.width = tracker.source.width; problem.height = tracker.source.height;
  problem.settings = tracker.solve_settings;
  if (tracker.lens.known) problem.known = tracker.lens;
  pts.clear();
  if (!tracker.frames) return problem;
  for (const auto& segment : tracker.frames->segments)
    for (const auto& span : segment->frames)
      if (span.pts >= first_pts && span.pts <= last_pts) pts.push_back(span.pts);
  std::ranges::sort(pts);
  pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
  problem.frames = std::uint32_t(pts.size());
  for (const auto& point : tracker.points) {
    if (point.is_surface() || !point.samples) continue;
    const auto* times = keyed ? keyed->times(point.id) : nullptr;
    CameraSolveTrack track;
    track.id = point.id; track.manual = !point.automatic;
    for (const auto& o : tracking_observations(*tracker.frames, *point.samples)) {
      if (!o.valid || o.frame.pts < first_pts || o.frame.pts > last_pts || tracking_excluded(point, times, o.frame)) continue;
      const auto at = std::ranges::lower_bound(pts, o.frame.pts);
      if (at == pts.end() || *at != o.frame.pts) continue;
      track.observations.push_back({std::uint32_t(at - pts.begin()), o.position});
    }
    if (track.observations.size() >= 2) problem.tracks.push_back(std::move(track));
  }
  return problem;
}

CameraSolveWarmStart camera_solve_warm_start(const CameraSolve& solve, const CameraSolveProblem& problem, const std::vector<std::int64_t>& pts) {
  CameraSolveWarmStart warm;
  warm.lens = solve.lens;
  const auto& d = solve.diagnostics;
  warm.focal_released = d.focal_released; warm.k1_released = d.k1_released; warm.k2_released = d.k2_released;
  warm.rotation_only = std::ranges::any_of(solve.tracks, [](const SolvedTrack& t) { return t.state == SolvedTrackState::direction; });
  warm.parallax = d.parallax;
  warm.mode = solve.settings.mode == CameraSolveMode::rotation_only ? CameraSolveMode::rotation_only : CameraSolveMode::automatic;
  const auto frame_of = [&](std::int64_t value) -> std::int32_t {
    const auto at = std::ranges::lower_bound(pts, value);
    return at != pts.end() && *at == value ? std::int32_t(at - pts.begin()) : -1;
  };
  warm.reference = frame_of(solve.reference_pts);
  for (const auto& camera : solve.cameras)
    if (const auto frame = frame_of(camera.pts); frame >= 0) warm.poses.push_back({std::uint32_t(frame), camera.rotation, camera.center});
  warm.points.resize(problem.tracks.size());
  for (std::size_t t = 0; t < problem.tracks.size(); ++t)
    if (const auto* track = solved_track(solve, problem.tracks[t].id);
        track && (track->state == SolvedTrackState::landmark || track->state == SolvedTrackState::direction))
      warm.points[t] = track->position;
  return warm;
}

std::shared_ptr<CameraSolve> camera_solve_snapshot(CameraSolveResult result, const std::vector<std::int64_t>& pts, std::uint64_t inputs,
                                                   double* reference_depth) {
  auto& raw = result.solve;
  for (std::size_t f = 0; f < result.camera_of_frame.size() && f < pts.size(); ++f) {
    if (const auto c = result.camera_of_frame[f]; c >= 0) raw.cameras[std::size_t(c)].pts = pts[f];
    else if (!raw.cameras.empty()) raw.unsolved.push_back(pts[f]);
  }
  raw.inputs = inputs;
  if (result.reference_frame < pts.size()) raw.reference_pts = pts[result.reference_frame];
  index_camera_solve(raw);
  // One immutable snapshot, complete before its bytes are reserved in the shared RAM ledger (history shares it,
  // never copies it).
  auto solve = make_accounted_camera_solve(std::move(raw));
  if (reference_depth) *reference_depth = camera_solve_reference_depth(*solve);
  return solve;
}

CameraTrackJob::CameraTrackJob(CameraTrackRequest request) : request_(std::move(request)), state_(std::make_shared<State>()) {
  if (!request_.document || !request_.reader_source) throw std::runtime_error("Camera Track needs footage");
  submit_tracking_analysis(state_->stop, [state = state_, request = request_] {
    CameraTrackSnapshot result;
    const auto stop = state->stop.get_token();
    const auto update = [&](const auto& edit) { std::lock_guard lock(state->mutex); edit(state->snapshot); };
    try {
      auto scratch = PlaybackCache::instance().reserve(16ULL << 20);
      if (!scratch) throw std::runtime_error("No tracking workspace memory available");
      const auto* image = request.document->raster.find_image(request.footage);
      if (!image || !image->video) throw std::runtime_error("Footage timing disappeared");
      // The playback range's display correspondence (timeline frame -> decoded source time).
      const auto count = std::int64_t(request.timeline_end) - request.timeline_begin + 1;
      if (count < 2 || count > 1000000) throw std::runtime_error("The playback range must hold at least two frames");
      std::vector<std::pair<double, int>> display;
      const auto table = VideoTimeTable::compile(*request.document, *image);
      const auto cadence = request.reader_source->cadence(false);
      for (std::int64_t f = request.timeline_begin; f <= request.timeline_end && !stop.stop_requested(); ++f)
        if (const auto source = table->source(double(f) / request.fps)) {
          const auto mapped = video_cadence_correspondence(*source, image->video->retime.remove_duplicates, cadence.get());
          display.emplace_back(mapped.pending ? *source : mapped.source, static_cast<int>(f));
        }
      std::ranges::sort(display);
      const auto exclusion = tracking_exclusion(*request.document, *image, request.tracker, request.fps, cadence.get(), stop);
      auto tracker = request.intent;
      std::int64_t first_pts{}, last_pts{};
      // Without a known lens, the multi-view depth model's field of view (when installed) is the
      // focal-length prior: frames spread over the solved range (motion-tracking.md 11.4). It reads its
      // own frames, so it runs beside feature tracking instead of after it.
      const bool refining = request.refine || request.intent.solve_settings.mode == CameraSolveMode::refine;
      std::future<std::optional<MultiViewFocalPrior>> focal_prior;
      if (!request.intent.lens.known && !refining && display.size() >= 2) {
        std::vector<double> seconds;
        for (const auto& shown : display) seconds.push_back(shown.first);
        focal_prior = std::async(std::launch::async, [&request, seconds = std::move(seconds), stop] {
          return multi_view_focal_prior(*request.reader_source, seconds, request.intent.source.width, request.intent.source.height, stop);
        });
      }
      if (request.track) {
        update([](CameraTrackSnapshot& s) { s.stage = "Tracking features"; });
        auto run = track_camera_features(request, display, stop, [&](const CameraFeatureProgress& progress) {
          update([&](CameraTrackSnapshot& s) {
            s.frames = progress.frames; s.total = progress.total; s.live = progress.live; s.tracks = progress.tracks;
            s.stage = progress.stage.empty() ? "Tracking features" : progress.stage;
            s.fraction = .7 * double(progress.frames) / double(std::max<std::size_t>(1, progress.total));
            s.pixels = progress.pixels; s.timeline_frame = progress.timeline_frame;
          });
        });
        result.timing = run.timing; result.algorithm = run.algorithm;
        result.frames_table = run.frames;
        first_pts = run.first_pts; last_pts = run.last_pts;
        // The tracker the solve reads: manual, linked and corrected automatic tracks kept, the other automatic
        // tracks replaced by this run's.
        tracker.frames = run.frames;
        std::vector<Uuid> previous;
        for (const auto& point : tracker.points)
          if (point.automatic && std::ranges::find(request.keep, point.id) == request.keep.end()) previous.push_back(point.id);
        (void)tracker.points.erase(previous);
        const auto room = kTrackingPointLimit > tracker.points.size() ? kTrackingPointLimit - tracker.points.size() : 0;
        if (run.tracks.size() > room) {
          // Over the per-tracker limit: keep the longest-lived automatic tracks.
          std::ranges::stable_sort(run.tracks, std::greater{}, [](const PointTrackIntent& p) { return p.samples->summary.valid; });
          run.tracks.resize(room);
        }
        for (const auto& point : run.tracks) tracker.points.push_back(point);
        tracker.points.check_ids();
        result.tracks = run.tracks.size();
        result.automatic = std::make_shared<const std::vector<PointTrackIntent>>(std::move(run.tracks));
      } else {
        if (!tracker.frames) throw std::runtime_error("Nothing is tracked yet: run Camera Track");
        // Solve: the tracked source frames the playback range shows.
        if (display.empty()) throw std::runtime_error("The playback range shows no frame of this footage");
        const auto first = tracker.frames->at_time(display.front().first), last = tracker.frames->at_time(display.back().first);
        if (!first || !last) throw std::runtime_error("The playback range is not tracked yet: run Camera Track");
        first_pts = tracker.frames->frame(*first)->pts; last_pts = tracker.frames->frame(*last)->pts;
      }
      if (stop.stop_requested()) throw std::runtime_error("stopped");
      update([](CameraTrackSnapshot& s) { s.stage = "Solving"; s.fraction = std::max(s.fraction, .7); });
      auto solver = make_camera_solver();
      if (!solver) throw std::runtime_error("Camera solving unavailable: provision the optional Ceres SDK and rebuild");
      solver->set_lanes(static_cast<unsigned>(WorkPool::shared().lanes()));
      std::vector<std::int64_t> pts;
      std::string lens_prior;
      auto problem = camera_solve_problem(tracker, &exclusion, first_pts, last_pts, pts);
      if (request.refine) problem.settings.mode = CameraSolveMode::refine;
      if (problem.settings.mode == CameraSolveMode::refine) {
        if (!request.intent.solve || request.intent.solve->cameras.empty()) throw std::runtime_error("Refine starts from an accepted camera solve: solve with Auto first");
        problem.warm = camera_solve_warm_start(*request.intent.solve, problem, pts);
      }
      if (focal_prior.valid()) {
        update([](CameraTrackSnapshot& s) { s.stage = "Estimating the lens with the AI model"; });
        const auto prior = focal_prior.get();
        if (prior && !problem.known.known && problem.settings.mode != CameraSolveMode::refine) {
          problem.focal_prior = prior->focal;
          problem.focal_prior_sigma = kMultiViewFocalSigma;
          lens_prior = "focal prior " + std::to_string(std::lround(prior->focal)) + " px from the AI model (" +
              std::to_string(prior->frames) + " frames, " + prior->device + ")";
        }
        if (stop.stop_requested()) throw std::runtime_error("stopped");
      }
      const auto began = std::chrono::steady_clock::now();
      auto solved = solver->solve(problem, stop, [&](const CameraSolveStage& stage) {
        update([&](CameraTrackSnapshot& s) { s.stage = "Solving: " + stage.label; s.fraction = .7 + .3 * stage.fraction; });
      });
      result.timing.solve = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
      if (result.algorithm.empty()) result.algorithm = solver->provenance();
      else result.algorithm += "; " + solver->provenance();
      if (!lens_prior.empty()) result.algorithm += "; " + lens_prior;
      result.solve = camera_solve_snapshot(std::move(solved), pts, camera_solve_inputs_digest(tracker, &exclusion), &result.reference_depth);
    } catch (const std::exception& e) {
      if (!stop.stop_requested()) result.error = e.what();
    } catch (...) {
      result.error = "Unknown camera solve failure";
    }
    std::lock_guard lock(state->mutex);
    auto& s = state->snapshot;
    s.finished = true; s.stopped = stop.stop_requested();
    s.error = std::move(result.error); s.frames_table = std::move(result.frames_table); s.automatic = std::move(result.automatic);
    s.solve = std::move(result.solve); s.reference_depth = result.reference_depth; s.timing = result.timing;
    s.algorithm = std::move(result.algorithm);
    s.tracks = std::max(s.tracks, result.tracks);
    s.fraction = 1;
  });
}
CameraTrackJob::~CameraTrackJob() { stop(); }
void CameraTrackJob::stop() noexcept { state_->stop.request_stop(); }
CameraTrackSnapshot CameraTrackJob::snapshot() const { std::lock_guard lock(state_->mutex); return state_->snapshot; }
} // namespace vecto::core
