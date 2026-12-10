#include "vecto/core/camera_solve.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::array<std::pair<CameraSolveMode, std::string_view>, 3> kModes{{
    {CameraSolveMode::automatic, "auto"}, {CameraSolveMode::rotation_only, "rotation_only"}, {CameraSolveMode::refine, "refine"}}};
constexpr std::array<std::pair<CameraSolveOutcome, std::string_view>, 4> kOutcomes{{
    {CameraSolveOutcome::camera_and_depth, "camera_and_depth"}, {CameraSolveOutcome::rotation_only, "rotation_only"},
    {CameraSolveOutcome::insufficient, "insufficient"}, {CameraSolveOutcome::ambiguous, "ambiguous"}}};
constexpr std::array<std::pair<SolvedTrackState, std::string_view>, 5> kStates{{
    {SolvedTrackState::landmark, "landmark"}, {SolvedTrackState::direction, "direction"}, {SolvedTrackState::rejected, "rejected"},
    {SolvedTrackState::erratic, "erratic"}, {SolvedTrackState::unused, "unused"}}};
template <class T, std::size_t N> std::string_view name_of(const std::array<std::pair<T, std::string_view>, N>& table, T value) noexcept {
  for (const auto& [v, n] : table) if (v == value) return n;
  return {};
}
template <class T, std::size_t N> std::optional<T> value_of(const std::array<std::pair<T, std::string_view>, N>& table, std::string_view name) noexcept {
  for (const auto& [v, n] : table) if (n == name) return v;
  return std::nullopt;
}
bool finite(const std::array<double, 3>& v) noexcept { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
bool finite_positive(double v) noexcept { return std::isfinite(v) && v >= 0; }
std::string fixed(double value, int digits) {
  char text[48]; std::snprintf(text, sizeof text, "%.*f", digits, value); return text;
}
} // namespace

std::string_view camera_solve_mode_name(CameraSolveMode mode) noexcept { return name_of(kModes, mode); }
std::optional<CameraSolveMode> camera_solve_mode_of_name(std::string_view name) noexcept { return value_of(kModes, name); }
std::string_view camera_solve_mode_label(CameraSolveMode mode) noexcept {
  return mode == CameraSolveMode::rotation_only ? "Rotation Only" : mode == CameraSolveMode::refine ? "Refine" : "Auto";
}
std::string_view camera_solve_outcome_name(CameraSolveOutcome outcome) noexcept { return name_of(kOutcomes, outcome); }
std::optional<CameraSolveOutcome> camera_solve_outcome_of_name(std::string_view name) noexcept { return value_of(kOutcomes, name); }
std::string_view camera_solve_outcome_label(CameraSolveOutcome outcome) noexcept {
  switch (outcome) {
    case CameraSolveOutcome::camera_and_depth: return "Camera and depth recovered";
    case CameraSolveOutcome::rotation_only: return "Rotation-only camera: depth unavailable";
    case CameraSolveOutcome::insufficient: return "Insufficient reliable observations";
    case CameraSolveOutcome::ambiguous: return "Ambiguous reconstruction";
  }
  return {};
}
std::string_view solved_track_state_name(SolvedTrackState state) noexcept { return name_of(kStates, state); }
std::optional<SolvedTrackState> solved_track_state_of_name(std::string_view name) noexcept { return value_of(kStates, name); }

bool valid_camera_solve_settings(const CameraSolveSettings& settings) noexcept {
  return camera_solve_mode_name(settings.mode).size() && settings.features >= kCameraSolveFeaturesMin &&
      settings.features <= kCameraSolveFeaturesMax;
}

std::array<double, 3> solved_euler(const std::array<double, 9>& a, const std::array<double, 3>* near) noexcept {
  constexpr double kDegrees = 57.29577951308232;
  // R = Rz Ry Rx: a[6] = -sin Y, a[7] = cos Y sin X, a[8] = cos Y cos X, a[0] = cos Y cos Z, a[3] = cos Y sin Z.
  const double cosine = std::hypot(a[0], a[3]);
  std::array<std::array<double, 3>, 2> candidates;
  if (cosine > 1e-8) {
    const std::array<double, 3> principal{std::atan2(a[7], a[8]) * kDegrees, std::atan2(-a[6], cosine) * kDegrees,
                                          std::atan2(a[3], a[0]) * kDegrees};
    candidates = {principal, std::array<double, 3>{principal[0] + 180, 180 - principal[1], principal[2] + 180}};
  } else {
    // Gimbal lock: only X - Z (Y = +90) or X + Z (Y = -90) is determined.
    const double sign = -a[6] > 0 ? 1. : -1.;
    const double z = near ? (*near)[2] : 0;
    const std::array<double, 3> locked{sign * (std::atan2(a[1], a[4]) * kDegrees + z), sign * 90, z};
    candidates = {locked, locked};
  }
  if (!near) return candidates[0];
  double best = std::numeric_limits<double>::infinity();
  std::array<double, 3> chosen = candidates[0];
  for (auto candidate : candidates) {
    double distance{};
    for (std::size_t i = 0; i < 3; ++i) {
      candidate[i] += 360 * std::round(((*near)[i] - candidate[i]) / 360);
      distance += ((*near)[i] - candidate[i]) * ((*near)[i] - candidate[i]);
    }
    if (distance < best) { best = distance; chosen = candidate; }
  }
  return chosen;
}

void index_camera_solve(CameraSolve& solve) {
  solve.by_track.resize(solve.tracks.size());
  for (std::uint32_t i = 0; i < solve.by_track.size(); ++i) solve.by_track[i] = i;
  std::ranges::sort(solve.by_track, {}, [&](std::uint32_t i) { return solve.tracks[i].track.handle(); });
  // Camera -> world rotations as native Euler angles, each turned to the branch nearest its predecessor.
  solve.euler.clear();
  solve.euler.reserve(solve.cameras.size());
  for (const auto& camera : solve.cameras) {
    const auto r = solved_rotation_matrix(camera.rotation);
    const std::array<double, 9> to_world{r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8]};
    if (solve.euler.empty()) { solve.euler.push_back(solved_euler(to_world, nullptr)); continue; }
    const auto previous = solve.euler.back();
    solve.euler.push_back(solved_euler(to_world, &previous));
  }
  solve.center_mean = {};
  for (const auto& camera : solve.cameras)
    for (std::size_t i = 0; i < 3; ++i) solve.center_mean[i] += camera.center[i];
  if (!solve.cameras.empty())
    for (auto& value : solve.center_mean) value /= double(solve.cameras.size());
}

bool valid_camera_solve(const CameraSolve& solve) noexcept {
  if (!solve.revision || !valid_camera_solve_settings(solve.settings) || camera_solve_outcome_name(solve.outcome).empty() ||
      solve.cameras.size() > kCameraSolveCameraLimit || solve.tracks.size() > kTrackingPointLimit ||
      !std::isfinite(solve.scene_scale) || solve.scene_scale <= 0 || !finite(solve.scene_origin) || solve.message.size() > 65536)
    return false;
  // The solved lens's limits (its principal point and invertibility were the solver's to keep).
  if (!solve.cameras.empty() && (!solve.lens.known || !valid_tracking_lens([&] { auto lens = solve.lens; lens.known = false; return lens; }(), 0, 0)))
    return false;
  for (std::size_t i = 0; i < solve.cameras.size(); ++i) {
    const auto& c = solve.cameras[i];
    const auto& q = c.rotation;
    const double norm = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if ((i && solve.cameras[i - 1].pts >= c.pts) || !std::isfinite(norm) || std::abs(norm - 1) > 1e-6 || !finite(c.center) ||
        !finite_positive(c.error) || !finite_positive(c.coverage) || c.coverage > 1) return false;
  }
  std::uint64_t observations{};
  for (const auto& t : solve.tracks) {
    if (t.track.empty() || solved_track_state_name(t.state).empty() || !finite(t.position) || !finite_positive(t.error) ||
        !finite_positive(t.max_error)) return false;
    observations += t.observations.size();
    if (observations > kCameraSolveObservationLimit) return false;
    for (const auto& o : t.observations)
      if (o.camera >= solve.cameras.size() || !finite_positive(o.error) || !std::isfinite(o.observed[0]) || !std::isfinite(o.observed[1])) return false;
  }
  // Unsolved frames: sorted, unique, never a solved camera's frame.
  if (solve.unsolved.size() > kCameraSolveCameraLimit) return false;
  for (std::size_t i = 0; i < solve.unsolved.size(); ++i)
    if ((i && solve.unsolved[i - 1] >= solve.unsolved[i]) || solved_camera_at(solve, solve.unsolved[i])) return false;
  if (solve.by_track.size() != solve.tracks.size()) return false;
  for (std::size_t i = 0; i < solve.by_track.size(); ++i)
    if (solve.by_track[i] >= solve.tracks.size() || (i && solve.tracks[solve.by_track[i - 1]].track.handle() >=
        solve.tracks[solve.by_track[i]].track.handle())) return false;
  const auto& d = solve.diagnostics;
  return finite_positive(d.rms) && finite_positive(d.median) && finite_positive(d.p95) && finite_positive(d.seconds) &&
      std::isfinite(d.focal_sigma) && std::isfinite(d.k1_sigma) && std::isfinite(d.k2_sigma) && std::isfinite(d.angle_median) &&
      std::isfinite(d.parallax) && std::isfinite(d.centre_inliers) && std::isfinite(d.edge_inliers) && d.centre_inliers <= 1 && d.edge_inliers <= 1 &&
      std::isfinite(d.centre_rms) && std::isfinite(d.edge_rms);
}

const SolvedCamera* solved_camera_at(const CameraSolve& solve, std::int64_t pts) noexcept {
  const auto at = std::ranges::lower_bound(solve.cameras, pts, {}, &SolvedCamera::pts);
  return at != solve.cameras.end() && at->pts == pts ? &*at : nullptr;
}
const SolvedCamera* camera_solve_scene_reference(const CameraSolve& solve) noexcept {
  if (solve.cameras.empty()) return nullptr;
  const auto at = std::ranges::lower_bound(solve.cameras, solve.reference_pts, {}, &SolvedCamera::pts);
  if (at == solve.cameras.end()) return &solve.cameras.back();
  if (at->pts == solve.reference_pts || at == solve.cameras.begin()) return &*at;
  const auto before = std::prev(at);
  // Distances as unsigned magnitudes: no overflow for any pair of PTS.
  const auto gap = [](std::int64_t a, std::int64_t b) { return a > b ? std::uint64_t(a) - std::uint64_t(b) : std::uint64_t(b) - std::uint64_t(a); };
  return gap(solve.reference_pts, before->pts) <= gap(at->pts, solve.reference_pts) ? &*before : &*at;
}
double camera_solve_reference_depth(const CameraSolve& solve) {
  std::vector<double> depths;
  for (const auto& track : solve.tracks)
    if (track.state == SolvedTrackState::landmark && track.position[2] > 0) depths.push_back(track.position[2]);
  if (depths.empty()) return 1;
  const auto mid = depths.begin() + std::ptrdiff_t(depths.size() / 2);
  std::nth_element(depths.begin(), mid, depths.end());
  return *mid;
}
const SolvedTrack* solved_track(const CameraSolve& solve, Uuid track) noexcept {
  const auto at = std::ranges::lower_bound(solve.by_track, track.handle(), {}, [&](std::uint32_t i) { return solve.tracks[i].track.handle(); });
  return at != solve.by_track.end() && solve.tracks[*at].track == track ? &solve.tracks[*at] : nullptr;
}

std::uint64_t camera_solve_inputs_digest(const MotionTrackerIntent& tracker, const TrackingExclusion* keyed, CameraSolveSampleMemo* memo) {
  ContentHasher hash;
  hash << std::string_view("camera-solve-inputs-2") << tracking_lens_digest(tracker.lens) << tracker.lens.known
       << tracker.lens.focal << tracker.lens.center.x << tracker.lens.center.y;
  // Refine is an input of the next run, not a different model (m5): it solves with the accepted solve's
  // mode (Auto or Rotation Only, what its snapshot records), so choosing it never makes a solve outdated.
  auto mode = tracker.solve_settings.mode;
  if (mode == CameraSolveMode::refine)
    mode = tracker.solve && tracker.solve->settings.mode == CameraSolveMode::rotation_only ? CameraSolveMode::rotation_only : CameraSolveMode::automatic;
  hash << mode << tracker.solve_settings.features << tracker.solve_settings.estimate_distortion;
  CameraSolveSampleMemo kept;
  const auto samples_digest = [&](const std::shared_ptr<const TrackSamples>& samples) -> std::uint64_t {
    if (!samples) return 0;
    if (memo) {
      if (const auto found = memo->find(samples.get()); found != memo->end()) return kept.insert(*found).first->second.second;
    }
    ContentHasher one;
    one << std::string_view(samples->encoded);
    const auto value = one.finish().low;
    if (memo) kept.emplace(samples.get(), std::pair{samples, value});
    return value;
  };
  for (const auto& point : tracker.points) {
    if (point.is_surface()) continue;
    hash << std::string_view(point.id.text()) << point.enabled << point.automatic << samples_digest(point.samples);
    if (const auto* times = keyed ? keyed->times(point.id) : nullptr)
      for (const auto& [seconds, on] : times->times) hash << seconds << on;
  }
  if (memo) *memo = std::move(kept);
  const auto value = hash.finish().low;
  return value ? value : 1;
}

std::array<double, 9> solved_rotation_matrix(const std::array<double, 4>& q) noexcept {
  const double w = q[0], x = q[1], y = q[2], z = q[3];
  return {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
          2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
          2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
}

std::optional<Point> solved_project(const SolvedCamera& camera, const TrackingLens& lens, const std::array<double, 3>& world) noexcept {
  const auto r = solved_rotation_matrix(camera.rotation);
  const std::array d{world[0] - camera.center[0], world[1] - camera.center[1], world[2] - camera.center[2]};
  const double cx = r[0] * d[0] + r[1] * d[1] + r[2] * d[2];
  const double cy = r[3] * d[0] + r[4] * d[1] + r[5] * d[2];
  const double cz = r[6] * d[0] + r[7] * d[1] + r[8] * d[2];
  if (!(cz > 1e-12)) return std::nullopt;
  const Point ideal{lens.center.x + lens.focal * cx / cz, lens.center.y + lens.focal * cy / cz};
  return tracking_lens_active(lens) ? tracking_lens_distort(lens, ideal) : ideal;
}

std::string camera_solve_summary(const CameraSolve& solve) {
  const auto& d = solve.diagnostics;
  std::string text(camera_solve_outcome_label(solve.outcome));
  if (!solve.cameras.empty()) {
    text += " · RMS " + fixed(d.rms, 2) + " px · " + std::to_string(d.solved_frames) + "/" + std::to_string(d.frames) + " frames";
    if (solve.lens_supplied) {
      text += " · focal " + fixed(solve.lens.focal, 0) + " px (known " +
          (lens_model_fisheye(solve.lens.model) ? std::string(kLensModelLabels[std::size_t(solve.lens.model)]) + " lens)" : std::string("lens)"));
    } else if (!camera_solve_published(solve.outcome)) {
      // Ambiguous or Insufficient: no confident lens (the message says what could not be determined).
      text += " · lens not determined";
    } else {
      text += " · focal " + fixed(solve.lens.focal, 0) + " px";
      if (!d.focal_released) text += " (locked)";
      else if (d.uncertainty_groups) text += " ± " + fixed(d.focal_sigma, 0);
      else text += " (uncertainty not estimated)";
      if (d.k1_released) text += " · k1 " + fixed(solve.lens.k1, 3) + " ± " + fixed(d.k1_sigma, 3);
      if (d.k2_released) text += " · k2 " + fixed(solve.lens.k2, 4) + " ± " + fixed(d.k2_sigma, 4);
      if (!solve.settings.estimate_distortion) text += " (assuming an undistorted lens)";
    }
    if (solve.outcome == CameraSolveOutcome::camera_and_depth)
      text += " · " + std::to_string(d.landmarks) + " landmarks, angle median " + fixed(d.angle_median, 1) + "°";
    text += " · coverage " + fixed(100 * d.coverage_mean, 0) + "%";
  }
  if (d.erratic) text += " · " + std::to_string(d.erratic) + " erratic tracks excluded";
  if (!solve.message.empty()) text += " — " + solve.message;
  return text;
}
std::string camera_solve_warning(const CameraSolve& solve, const std::function<std::string(std::int64_t)>& frame_label) {
  const auto& d = solve.diagnostics;
  if (!d.suspected) return {};
  std::string text = "Rolling shutter or in-camera stabilization suspected";
  const auto n = std::int32_t(solve.cameras.size());
  if (d.suspect_first >= 0 && d.suspect_last >= d.suspect_first && d.suspect_last < n && frame_label)
    text += " (frames " + frame_label(solve.cameras[std::size_t(d.suspect_first)].pts) + "–" +
        frame_label(solve.cameras[std::size_t(d.suspect_last)].pts) + ")";
  std::vector<std::string> evidence;
  if (d.readout_sigma > 0 && std::abs(d.readout) >= 3 * d.readout_sigma)
    evidence.push_back(std::string("residuals follow the image ") + (d.readout_axis ? "rows" : "columns") + " with the motion (readout ≈ " +
                       fixed(std::abs(d.readout), 2) + " ± " + fixed(d.readout_sigma, 2) + " frame, " + fixed(100 * d.readout_share, 0) +
                       "% of the residual)");
  if (d.scale_jitter >= 3) evidence.push_back("the image scale jumps between frames (" + fixed(d.scale_jitter, 1) + "x the noise)");
  for (std::size_t i = 0; i < evidence.size(); ++i) text += (i ? "; " : ": ") + evidence[i];
  return text + " — not corrected; the solve treats it as noise";
}
std::string camera_solve_unsolved_text(const CameraSolve& solve, const std::function<std::string(std::int64_t)>& frame_label) {
  if (solve.unsolved.empty()) return {};
  const auto label = [&](std::int64_t pts) { return frame_label ? frame_label(pts) : std::string{}; };
  // Runs: consecutive unsolved frames (no solved camera between them).
  std::vector<std::pair<std::int64_t, std::int64_t>> runs;
  for (const auto pts : solve.unsolved) {
    if (!runs.empty()) {
      const auto between = std::ranges::lower_bound(solve.cameras, runs.back().second, {}, &SolvedCamera::pts);
      if (between == solve.cameras.end() || between->pts > pts) { runs.back().second = pts; continue; }
    }
    runs.push_back({pts, pts});
  }
  std::string text = std::to_string(solve.unsolved.size()) + " unsolved";
  if (!frame_label) return text;
  constexpr std::size_t kShown = 4;
  for (std::size_t i = 0; i < runs.size() && i < kShown; ++i)
    text += (i ? ", " : ": ") + label(runs[i].first) + (runs[i].first == runs[i].second ? std::string{} : "–" + label(runs[i].second));
  if (runs.size() > kShown) text += ", …";
  return text;
}
double camera_solve_high_error(const CameraSolve& solve) noexcept { return std::max(1., 2 * solve.diagnostics.rms); }
double camera_solve_warning_error(const CameraSolve& solve) noexcept { return .75 * camera_solve_high_error(solve); }
std::shared_ptr<CameraSolve> make_accounted_camera_solve(CameraSolve&& solve, bool required) {
  struct Held final { CameraSolve solve; std::shared_ptr<void> memory; };
  auto memory = PlaybackCache::instance().reserve(camera_solve_bytes(solve), false, false, required);
  if (!memory) throw std::runtime_error("Tracking memory budget exhausted; previous result retained");
  auto held = std::make_shared<Held>(Held{std::move(solve), std::move(memory)});
  return std::shared_ptr<CameraSolve>(held, &held->solve);
}
std::size_t camera_solve_bytes(const CameraSolve& solve) noexcept {
  std::size_t bytes = sizeof(CameraSolve) + solve.cameras.capacity() * sizeof(SolvedCamera) + solve.tracks.capacity() * sizeof(SolvedTrack) +
                      solve.message.capacity() + solve.by_track.capacity() * sizeof(std::uint32_t) + solve.euler.capacity() * sizeof(std::array<double, 3>) +
                      solve.unsolved.capacity() * sizeof(std::int64_t);
  for (const auto& track : solve.tracks) bytes += track.observations.capacity() * sizeof(SolvedObservation);
  return bytes;
}
} // namespace vecto::core
