// The packed point cloud of a camera solve (TRACK-003 T3a-2; spec 11.3).
#include "vecto/core/solve_point_cloud.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>

namespace vecto::core {
std::shared_ptr<const SolvePointCloud> make_solve_point_cloud(std::shared_ptr<const CameraSolve> solve, const std::vector<bool>& omitted) {
  if (!solve) return nullptr;
  std::vector<std::uint32_t> landmarks;
  for (std::uint32_t t = 0; t < solve->tracks.size(); ++t) {
    const auto& track = solve->tracks[t];
    if (t < omitted.size() && omitted[t]) continue;
    if ((track.state == SolvedTrackState::landmark || track.state == SolvedTrackState::direction) &&
        std::isfinite(track.position[0]) && std::isfinite(track.position[1]) && std::isfinite(track.position[2]))
      landmarks.push_back(t);
  }
  if (landmarks.empty()) return nullptr;
  // A fixed shuffle (deterministic across runs): any prefix is an unbiased subsample.
  std::mt19937 shuffle(0x7ac3d5u);
  std::ranges::shuffle(landmarks, shuffle);
  auto cloud = std::make_shared<SolvePointCloud>();
  cloud->points.reserve(landmarks.size()); cloud->tracks = std::move(landmarks);
  cloud->point_of_track.assign(solve->tracks.size(), -1);
  for (const auto t : cloud->tracks) {
    const auto& track = solve->tracks[t];
    cloud->point_of_track[t] = std::int32_t(cloud->points.size());
    cloud->points.push_back({float(track.position[0]), float(track.position[1]), float(track.position[2]), track.error});
  }
  cloud->solve = std::move(solve);
  return cloud;
}

std::size_t solve_point_cloud_lod(std::size_t points, double width, double height, double scale) noexcept {
  constexpr double kCell = 36;          // device px^2 per point at full density
  constexpr std::size_t kFloor = 8000;
  if (!(scale > 0) || !(width > 0) || !(height > 0)) return std::min(points, kFloor);
  const double budget = width * height * scale * scale / kCell;
  return std::min(points, std::max(kFloor, std::size_t(std::min(budget, 1e9))));
}

int solve_point_cloud_band(float error, double warning, double high) noexcept {
  return double(error) > high ? 2 : double(error) > warning ? 1 : 0;
}
} // namespace vecto::core
