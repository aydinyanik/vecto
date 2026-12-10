// The solved camera on an evaluated frame (TRACK-003 T3a-1/T3b; motion-tracking.md 12.3).
#include "vecto/core/solved_camera_frame.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/solved_camera.hpp"
#include "vecto/core/temporal_track_sample.hpp"
#include "vecto/core/track_constraint.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
using Quaternion = std::array<double, 4>;
Quaternion conjugate(const Quaternion& q) noexcept { return {q[0], -q[1], -q[2], -q[3]}; }
Quaternion normalized(Quaternion q) noexcept {
  const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  if (n > 0) for (auto& v : q) v /= n;
  return q;
}
// The solved camera of one table frame (offset `k` of `segment`), or none.
const SolvedCamera* camera_on(const CameraSolve& solve, const TrackingFrameTable& table, std::uint32_t segment, std::int32_t k) {
  const auto frame = table.frame(TrackingFrameRef{segment, k});
  return frame ? solved_camera_at(solve, frame->pts) : nullptr;
}
// The rotation path at continuous offset `u` within the run of consecutive solved frames around
// `origin` (u clamps to the run's ends; at most kTemporalReach frames away).
std::optional<Quaternion> rotation_at(const CameraSolve& solve, const TrackingFrameTable& table, std::uint32_t segment, std::int32_t origin,
                                      double u) {
  if (!camera_on(solve, table, segment, origin) || !std::isfinite(u)) return std::nullopt;
  u = std::clamp(u, double(origin) - kTemporalReach, double(origin) + kTemporalReach);
  std::int32_t lo = origin, hi = origin;
  while (lo > std::int32_t(std::floor(u)) && camera_on(solve, table, segment, lo - 1)) --lo;
  while (hi < std::int32_t(std::ceil(u)) && camera_on(solve, table, segment, hi + 1)) ++hi;
  u = std::clamp(u, double(lo), double(hi));
  const auto i = std::min(std::int32_t(std::floor(u)), hi);
  const double t = u - i;
  const auto* a = camera_on(solve, table, segment, i);
  if (t <= 0 || i >= hi) return a->rotation;
  return solved_camera_between(*a, *camera_on(solve, table, segment, i + 1), t).rotation;
}
} // namespace

Quaternion solved_quaternion_product(const Quaternion& a, const Quaternion& b) noexcept {
  return {a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3], a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
          a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1], a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0]};
}

std::optional<SolvedCameraNow> solved_camera_now(const CameraSolve& solve, const TrackingFrameTable& table, const TrackFrame& frame, bool hold) {
  if (solve.cameras.empty() || !frame.a || solve.euler.size() != solve.cameras.size()) return std::nullopt;
  const auto a = table.frame(*frame.a);
  if (!a) return std::nullopt;
  const auto at_index = [&](const SolvedCamera* c) { return SolvedCameraNow{*c, solve.euler[std::size_t(c - solve.cameras.data())], false}; };
  const auto* exact = solved_camera_at(solve, a->pts);
  if (!exact) {
    // Hold: the nearest solved camera of the same tracked interval (earlier on a tie); never across
    // a cut or another interval (spec 6.2; review m9).
    const auto* segment = hold ? table.segment(frame.a->segment) : nullptr;
    if (!segment || segment->frames.empty()) return std::nullopt;
    const auto first = segment->frames.front().pts, last = segment->frames.back().pts;
    const auto at = std::ranges::lower_bound(solve.cameras, a->pts, {}, &SolvedCamera::pts);
    const SolvedCamera* before = at != solve.cameras.begin() && std::prev(at)->pts >= first ? &*std::prev(at) : nullptr;
    const SolvedCamera* after = at != solve.cameras.end() && at->pts <= last ? &*at : nullptr;
    if (!before && !after) return std::nullopt;
    auto held = at_index(before && (!after || a->pts - before->pts <= after->pts - a->pts) ? before : after);
    held.held = true;
    return held;  // a held camera does not move inside the shutter
  }
  auto now = at_index(exact);
  // Frame identity: toward frame B across an interpolated retime frame.
  const bool toward = frame.b && frame.fraction > 0;
  if (toward)
    if (const auto b = table.frame(*frame.b))
      if (const auto* next = solved_camera_at(solve, b->pts)) {
        now.camera = solved_camera_between(*exact, *next, frame.fraction);
        const auto& to = solve.euler[std::size_t(next - solve.cameras.data())];
        for (std::size_t i = 0; i < 3; ++i) now.hint[i] += frame.fraction * (to[i] - now.hint[i]);
      }
  // A shutter tap: the path's change from the centre's continuous position to the tap's.
  if (frame.shutter.delta == 0 || frame.shutter.hold) return now;
  const auto segment = frame.a->segment;
  const auto origin = frame.a->offset;
  const double u = origin + (frame.b && frame.b->segment == segment ? frame.fraction : 0.0);
  const auto centres = [&](std::int32_t k) -> std::optional<std::array<double, 3>> {
    const auto* c = camera_on(solve, table, segment, k);
    return c ? std::optional{c->center} : std::nullopt;
  };
  now.camera.center = temporal_tap<3>(centres, origin, u, frame.shutter, now.camera.center);
  const auto from = rotation_at(solve, table, segment, origin, u);
  const auto to = rotation_at(solve, table, segment, origin, u + frame.shutter.delta);
  if (from && to && *from != *to)  // R_tap = R(u + delta) R(u)^T R_centre (a held tap keeps the centre exactly)
    now.camera.rotation = normalized(solved_quaternion_product(solved_quaternion_product(*to, conjugate(*from)), now.camera.rotation));
  return now;
}

std::optional<Point> solved_track_point(const CameraSolve& solve, const SolvedCamera& camera, Uuid track) {
  const auto* found = solved_track(solve, track);
  if (!found || (found->state != SolvedTrackState::landmark && found->state != SolvedTrackState::direction)) return std::nullopt;
  // Beyond the lens model's monotone branch the distortion folds back: no reprojection there.
  if (tracking_lens_active(solve.lens)) {
    const auto r = solved_rotation_matrix(camera.rotation);
    const std::array d{found->position[0] - camera.center[0], found->position[1] - camera.center[1], found->position[2] - camera.center[2]};
    const double z = r[6] * d[0] + r[7] * d[1] + r[8] * d[2];
    if (!(z > 1e-12)) return std::nullopt;
    const double x = (r[0] * d[0] + r[1] * d[1] + r[2] * d[2]) / z, y = (r[3] * d[0] + r[4] * d[1] + r[5] * d[2]) / z;
    if (std::hypot(x, y) > tracking_lens_ideal_limit(solve.lens)) return std::nullopt;
  }
  return solved_project(camera, solve.lens, found->position);
}
std::optional<Point> solved_track_source(const MotionTrackerIntent& tracker, const TrackFrame& frame, Uuid track, bool hold, std::string& note) {
  const auto fallback = [&](std::string_view why) -> std::optional<Point> {
    note = "Solved Point: " + std::string(why) + "; the tracked sample is followed";
    return std::nullopt;
  };
  if (!tracker.solve || !camera_solve_published(tracker.solve->outcome)) return fallback("no solved camera");
  if (!tracker.frames || !frame.usable) return fallback("this frame shows no solved source frame");
  const auto camera = solved_camera_now(*tracker.solve, *tracker.frames, frame, hold);
  if (!camera) return fallback("no solved camera on this frame");
  const auto point = solved_track_point(*tracker.solve, camera->camera, track);
  if (!point) return fallback("the track has no landmark in view");
  return point;
}
} // namespace vecto::core
