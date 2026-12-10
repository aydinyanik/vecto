// Refine: the accepted solution as the start of a solve (TRACK-003 T3a-2; spec 11.3, 11.5).
#include "camera_solve_refine.hpp"
#include <cmath>

namespace vecto::motion_analysis {
namespace {
constexpr std::size_t kMinCameras = 2, kMinPoints = 20; // less of the accepted solution than this: a new initialisation
}
WarmStart warm_start(Reconstruction& rec, const SolveData& data, const core::CameraSolveWarmStart& warm, bool known_lens) {
  WarmStart result;
  rec.poses.assign(data.frames, {});
  rec.points.assign(data.by_track.size(), Eigen::Vector3d::Zero());
  rec.point_valid.assign(data.by_track.size(), false);
  rec.inlier.assign(data.observations.size(), true);
  rec.rotation_only = warm.rotation_only;
  if (!known_lens) {
    rec.lens = SolveLens::of(warm.lens);
    result.focal = warm.focal_released; result.k1 = warm.k1_released; result.k2 = warm.k2_released;
  }
  for (const auto& camera : warm.poses) {
    if (camera.frame >= data.frames) continue;
    const Eigen::Quaterniond q(camera.rotation[0], camera.rotation[1], camera.rotation[2], camera.rotation[3]);
    if (!std::isfinite(q.norm()) || q.norm() < 1e-9) continue;
    const Eigen::Vector3d centre(camera.center[0], camera.center[1], camera.center[2]);
    if (!centre.allFinite()) continue;
    auto& pose = rec.poses[camera.frame];
    const Eigen::Matrix3d r = q.normalized().toRotationMatrix();
    pose.set(r, warm.rotation_only ? Eigen::Vector3d::Zero() : Eigen::Vector3d(-r * centre));
    pose.registered = true;
    ++result.cameras;
  }
  for (std::size_t t = 0; t < data.by_track.size() && t < warm.points.size(); ++t) {
    if (!warm.points[t] || data.by_track[t].empty()) continue;
    const Eigen::Vector3d point((*warm.points[t])[0], (*warm.points[t])[1], (*warm.points[t])[2]);
    if (!point.allFinite()) continue;
    rec.points[t] = warm.rotation_only ? Eigen::Vector3d(point.normalized()) : point;
    rec.point_valid[t] = true;
    ++result.points;
  }
  if (result.cameras < kMinCameras || result.points < kMinPoints) {
    result.reason = std::to_string(result.cameras) + " of its cameras and " + std::to_string(result.points) + " of its landmarks match";
    return result;
  }
  // The gauge: the accepted reference camera stays fixed (the solved world keeps its frame); the
  // camera with the longest translation keeps its length on the gauge sphere (the world keeps its
  // scale; with the accepted reference at the origin this is its baseline).
  std::int32_t reference = -1;
  if (warm.reference >= 0 && std::uint32_t(warm.reference) < data.frames && rec.poses[std::uint32_t(warm.reference)].registered)
    reference = warm.reference;
  for (std::uint32_t f = 0; f < data.frames && reference < 0; ++f) if (rec.poses[f].registered) reference = std::int32_t(f);
  rec.reference = std::uint32_t(reference);
  double farthest = -1;
  rec.second = rec.reference;
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    if (!rec.poses[f].registered || f == rec.reference) continue;
    const double baseline = rec.poses[f].translation().norm();
    if (baseline > farthest) { farthest = baseline; rec.second = f; }
  }
  result.applied = rec.second != rec.reference && (rec.rotation_only || farthest > 1e-9);
  if (!result.applied) result.reason = "no second camera";
  return result;
}
} // namespace vecto::motion_analysis
