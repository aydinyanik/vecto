#include "camera_solve_rotation.hpp"
#include "camera_solve_geometry.hpp"
#include "camera_solve_incremental.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::motion_analysis {
bool reconstruct_rotation(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes,
                          const RotationOptions& options, std::stop_token stop) {
  rec.poses.assign(data.frames, {});
  rec.points.assign(data.by_track.size(), Eigen::Vector3d::UnitZ());
  rec.point_valid.assign(data.by_track.size(), false);
  rec.inlier.assign(data.observations.size(), true);
  rec.rotation_only = true;
  if (keyframes.size() < 2) return false;
  rec.reference = rec.second = keyframes.front();
  rec.poses[keyframes.front()].registered = true;
  // Chain each keyframe to the previous registered one (skipping one that cannot be aligned).
  std::uint32_t previous = keyframes.front();
  for (std::size_t i = 1; i < keyframes.size() && !stop.stop_requested(); ++i) {
    const auto k = keyframes[i];
    std::vector<Eigen::Vector2d> a, b;
    for (const auto o : data.by_frame[previous]) {
      const auto& ob = data.observations[o];
      if (const auto other = data.find(ob.track, k)) {
        a.push_back(rec.lens.normalise(ob.raw)); b.push_back(rec.lens.normalise(data.observations[*other].raw));
      }
    }
    const auto relative = rotation_between(a, b, rec.lens.focal, 2 * kInlierPx, 12);
    if (!relative) continue;
    rec.poses[k].set(relative->rotation * rec.poses[previous].rotation(), Eigen::Vector3d::Zero());
    rec.poses[k].registered = true;
    previous = k;
  }
  // Directions from each track's first registered observation (the world frame is the reference camera's).
  for (std::uint32_t t = 0; t < data.by_track.size(); ++t) {
    std::size_t seen{};
    for (const auto o : data.by_track[t]) {
      const auto& ob = data.observations[o];
      if (!rec.poses[ob.frame].registered) continue;
      if (!seen++) {
        const auto n = rec.lens.normalise(ob.raw);
        rec.points[t] = rec.poses[ob.frame].rotation().transpose() * Eigen::Vector3d(n.x(), n.y(), 1).normalized();
      }
    }
    rec.point_valid[t] = seen >= 2;
  }
  if (std::ranges::count_if(rec.poses, &SolvePose::registered) < 2 || stop.stop_requested()) return false;
  BundleOptions all;
  for (const auto k : keyframes) if (rec.poses[k].registered) all.frames.push_back(k);
  all.focal = options.focal; all.k1 = options.k1; all.focal_prior = options.focal_prior; all.focal_prior_sigma = options.focal_prior_sigma;
  all.iterations = 50;
  (void)bundle_adjust(rec, data, all, stop);
  (void)reject_outliers(rec, data, kInlierPx);
  (void)bundle_adjust(rec, data, all, stop);
  return !stop.stop_requested();
}

double rotation_span(const Reconstruction& rec) noexcept {
  const auto& reference = rec.poses[rec.reference];
  if (!reference.registered) return 0;
  const Eigen::Matrix3d r0 = reference.rotation();
  double best = 0;
  for (const auto& pose : rec.poses) {
    if (!pose.registered) continue;
    const Eigen::AngleAxisd delta(pose.rotation() * r0.transpose());
    best = std::max(best, std::abs(delta.angle()) * kDegrees);
  }
  return best;
}
} // namespace vecto::motion_analysis
