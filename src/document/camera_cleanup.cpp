// Clean Up plan of a camera solve's tracks (TRACK-003 T3a-2; spec 11.5 repair).
#include "vecto/core/camera_cleanup.hpp"
#include "vecto/core/motion_tracking.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core {
bool valid_camera_cleanup_settings(const CameraCleanupSettings& s) noexcept {
  const auto pixels = [](double v) { return std::isfinite(v) && v > 0 && v <= kCleanupPixelsMax; };
  return pixels(s.bad_frame_px) && pixels(s.high_error_px) && std::isfinite(s.worst_percent) && s.worst_percent > 0 &&
      s.worst_percent <= kCleanupPercentMax && s.short_frames >= 2 && s.short_frames <= kCleanupFramesMax;
}

CameraCleanupSettings camera_cleanup_defaults(const CameraSolve& solve) {
  CameraCleanupSettings settings;
  const auto tenth = [](double v) { return std::round(v * 10) / 10; };
  settings.bad_frame_px = tenth(std::clamp(3 * solve.diagnostics.rms, 1.5, kCleanupPixelsMax));
  settings.high_error_px = tenth(std::clamp(camera_solve_high_error(solve), .1, kCleanupPixelsMax));
  return settings;
}

CameraCleanupInputs camera_cleanup_inputs(const MotionTrackerIntent& tracker, const std::unordered_set<Uuid>& linked,
                                          const std::unordered_set<Uuid>& corrected) {
  CameraCleanupInputs inputs;
  const auto& solve = tracker.solve;
  if (!solve || solve->cameras.empty() || !tracker.frames) return inputs;
  inputs.solve = solve;
  const auto first = solve->cameras.front().pts, last = solve->cameras.back().pts;
  for (const auto& track : solve->tracks) for (const auto& o : track.observations) inputs.errors.push_back(o.error);
  std::ranges::sort(inputs.errors);
  for (const auto& point : tracker.points) {
    if (point.is_surface() || !point.samples) continue;
    CameraCleanupInputs::Track entry{point.id, point.automatic, point.locked, point.automatic && linked.contains(point.id),
                                     !point.automatic || corrected.contains(point.id), {}, solved_track(*solve, point.id)};
    for (const auto& o : tracking_observations(tracker, point))
      if (o.valid && o.frame.pts >= first && o.frame.pts <= last) entry.frames.push_back(o.frame.pts);
    if (!entry.frames.empty()) inputs.tracks.push_back(std::move(entry));
  }
  return inputs;
}

CameraCleanupPlan camera_cleanup_plan(const CameraCleanupInputs& inputs, const CameraCleanupSettings& settings) {
  CameraCleanupPlan plan;
  const auto* solve = inputs.solve.get();
  if (!solve || solve->cameras.empty() || !valid_camera_cleanup_settings(settings)) return plan;
  // The worst share: the error every observation above it exceeds (strictly), over all observations.
  double worst = std::numeric_limits<double>::infinity();
  if (settings.worst && !inputs.errors.empty()) {
    const auto keep = std::size_t(std::floor(double(inputs.errors.size()) * (1 - settings.worst_percent / 100)));
    if (keep < inputs.errors.size()) worst = keep ? double(inputs.errors[keep - 1]) : -1.;
  }
  for (const auto& track : inputs.tracks) {
    const auto* solved = track.solved;
    const bool short_lived = settings.short_lived && track.frames.size() < std::size_t(settings.short_frames);
    const bool high = settings.high_error && solved && (solved->state == SolvedTrackState::landmark || solved->state == SolvedTrackState::direction) &&
        double(solved->error) > settings.high_error_px;
    CameraCleanupPlan::Track entry{track.id, {}, short_lived || high};
    if (entry.whole) {
      entry.pts = track.frames;
    } else if (solved) {
      for (const auto& o : solved->observations) {
        const double error = o.error;
        if ((settings.bad_frames && error > settings.bad_frame_px) || error > worst)
          if (o.camera < solve->cameras.size()) entry.pts.push_back(solve->cameras[o.camera].pts);
      }
      std::ranges::sort(entry.pts);
      entry.pts.erase(std::unique(entry.pts.begin(), entry.pts.end()), entry.pts.end());
    }
    if (entry.pts.empty()) continue;
    // Manual and corrected tracks stay on unless asked for; locked tracks are never touched.
    if (track.corrected && !settings.corrected) { ++plan.kept_corrected; continue; }
    if (track.locked) { ++plan.locked; continue; }
    if (entry.whole && settings.delete_automatic && track.automatic) {
      if (!track.linked && !track.corrected) { plan.erase.push_back(track.id); continue; }
      ++plan.kept_linked;
    }
    plan.frames += entry.pts.size();
    plan.disable.push_back(std::move(entry));
  }
  return plan;
}
} // namespace vecto::core
