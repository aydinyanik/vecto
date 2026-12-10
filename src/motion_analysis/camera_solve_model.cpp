#include "camera_solve_model.hpp"
#include <algorithm>
#include <limits>

namespace vecto::motion_analysis {
std::optional<std::uint32_t> SolveData::find(std::uint32_t track, std::uint32_t frame) const noexcept {
  const auto& list = by_track[track];
  const auto at = std::ranges::lower_bound(list, frame, {}, [&](std::uint32_t o) { return observations[o].frame; });
  if (at == list.end() || observations[*at].frame != frame) return std::nullopt;
  return *at;
}

SolveData solve_data(const core::CameraSolveProblem& problem, const std::vector<bool>* excluded) {
  SolveData data;
  data.width = problem.width; data.height = problem.height; data.frames = problem.frames;
  data.by_track.resize(problem.tracks.size());
  data.by_frame.resize(problem.frames);
  data.manual.resize(problem.tracks.size());
  for (std::uint32_t t = 0; t < problem.tracks.size(); ++t) {
    const auto& track = problem.tracks[t];
    data.manual[t] = track.manual;
    if (excluded && (*excluded)[t]) continue;
    const double weight = track.manual ? core::kCameraSolveManualWeight : 1.;
    std::uint32_t last = 0; bool first = true;
    for (const auto& o : track.observations) {
      if (o.frame >= problem.frames || (!first && o.frame <= last) || !std::isfinite(o.position.x) || !std::isfinite(o.position.y)) continue;
      first = false; last = o.frame;
      const auto index = std::uint32_t(data.observations.size());
      data.observations.push_back({t, o.frame, {o.position.x, o.position.y}, weight});
      data.by_track[t].push_back(index);
      data.by_frame[o.frame].push_back(index);
    }
  }
  return data;
}

std::optional<Eigen::Vector2d> project(const Reconstruction& rec, std::uint32_t frame, const Eigen::Vector3d& point) noexcept {
  const auto& pose = rec.poses[frame];
  const Eigen::Vector3d c = rec.rotation_only ? Eigen::Vector3d(pose.rotation() * point) : pose.apply(point);
  if (!(c.z() > 1e-12)) return std::nullopt;
  return rec.lens.pixel(c.head<2>() / c.z());
}

double reprojection_error(const Reconstruction& rec, const SolveData& data, std::uint32_t observation) noexcept {
  const auto& ob = data.observations[observation];
  if (!rec.poses[ob.frame].registered || !rec.point_valid[ob.track]) return std::numeric_limits<double>::infinity();
  const auto p = project(rec, ob.frame, rec.points[ob.track]);
  return p ? (*p - ob.raw).norm() : std::numeric_limits<double>::infinity();
}

double triangulation_angle(const Reconstruction& rec, const SolveData& data, std::uint32_t track) noexcept {
  if (rec.rotation_only || !rec.point_valid[track]) return 0;
  // The rays from the registered inlier observations' camera centres; the largest pairwise angle
  // among the first, middle and last of them (time order spans the baseline).
  std::vector<Eigen::Vector3d> rays;
  for (const auto o : data.by_track[track]) {
    const auto& ob = data.observations[o];
    if (!rec.inlier[o] || !rec.poses[ob.frame].registered) continue;
    rays.push_back((rec.points[track] - rec.poses[ob.frame].center()).normalized());
  }
  if (rays.size() < 2) return 0;
  const std::array<std::size_t, 3> picks{0, rays.size() / 2, rays.size() - 1};
  double best = 0;
  for (std::size_t i = 0; i < 3; ++i)
    for (std::size_t j = i + 1; j < 3; ++j)
      best = std::max(best, std::acos(std::clamp(rays[picks[i]].dot(rays[picks[j]]), -1., 1.)) * kDegrees);
  return best;
}
} // namespace vecto::motion_analysis
