#include "dense_cloud_learned.hpp"

#include "vecto/core/camera_solve.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace vecto::core {
namespace {
using Vec3 = std::array<double, 3>;

constexpr double kPi = 3.14159265358979323846;
// A keyframe needs this many landmarks to scale its depth map, and they must agree with the scale
// to within this median relative difference (a window the model misread is left out whole).
constexpr std::size_t kMinLandmarks = 8;
constexpr double kMaxSpread = .2;

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double length(const Vec3& a) { return std::sqrt(dot(a, a)); }

// Row-major world -> camera rotation applied the other way (camera -> world).
Vec3 to_world(const std::array<double, 9>& r, const Vec3& v) {
  return {r[0] * v[0] + r[3] * v[1] + r[6] * v[2],
          r[1] * v[0] + r[4] * v[1] + r[7] * v[2],
          r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
}

// The model's depth at a source pixel, bilinear over confident pixels only (none where any of the
// four is not confident: an edge against the sky is not a measurement).
std::optional<double> model_depth(const MultiViewDepthResult& result, const LearnedDepthRequest& request, Point raw) {
  const double x = raw.x * result.width / request.source_width - .5;
  const double y = raw.y * result.height / request.source_height - .5;
  if (!(x >= 0) || !(y >= 0) || x > double(result.width - 1) || y > double(result.height - 1)) return std::nullopt;
  const auto x0 = static_cast<std::uint32_t>(x), y0 = static_cast<std::uint32_t>(y);
  const auto x1 = std::min(x0 + 1, result.width - 1), y1 = std::min(y0 + 1, result.height - 1);
  const double tx = x - x0, ty = y - y0;
  const auto at = [&](std::uint32_t px, std::uint32_t py) { return std::size_t(py) * result.width + px; };
  const std::size_t corners[4] = {at(x0, y0), at(x1, y0), at(x0, y1), at(x1, y1)};
  for (const auto index : corners) {
    if (!(result.confidence[index] >= kLearnedMinConfidence) || !(result.depth[index] > 0)) return std::nullopt;
  }
  const double top = result.depth[corners[0]] + (result.depth[corners[1]] - result.depth[corners[0]]) * tx;
  const double bottom = result.depth[corners[2]] + (result.depth[corners[3]] - result.depth[corners[2]]) * tx;
  return top + (bottom - top) * ty;
}
}  // namespace

LearnedDepth measure_learned_keyframe(const LearnedDepthRequest& request) {
  LearnedDepth learned;
  learned.nodes.resize(std::size_t(request.columns) * request.rows);
  const auto& solve = *request.solve;
  const auto& result = *request.result;
  if (result.depth.size() != std::size_t(result.width) * result.height || result.confidence.size() != result.depth.size())
    return learned;
  const auto& keyframe = solve.cameras[request.camera];
  const auto rotation = solved_rotation_matrix(keyframe.rotation);
  const auto depth_of = [&](const Vec3& world) { return dot({rotation[6], rotation[7], rotation[8]}, world - keyframe.center); };

  // The scale: solve depth / model depth over the landmarks the solve saw on this keyframe.
  std::vector<double> ratios;
  for (const auto& track : solve.tracks) {
    if (track.state != SolvedTrackState::landmark) continue;
    const bool observed = std::any_of(track.observations.begin(), track.observations.end(),
        [&](const SolvedObservation& observation) { return observation.camera == request.camera && observation.inlier; });
    if (!observed) continue;
    const double depth = depth_of(track.position);
    const auto pixel = solved_project(keyframe, solve.lens, track.position);
    if (!(depth > 0) || !pixel) continue;
    const auto model = model_depth(result, request, *pixel);
    if (model && *model > 0) ratios.push_back(depth / *model);
  }
  if (ratios.size() < kMinLandmarks) return learned;
  std::nth_element(ratios.begin(), ratios.begin() + std::ptrdiff_t(ratios.size() / 2), ratios.end());
  const double scale = ratios[ratios.size() / 2];
  std::vector<double> off;
  off.reserve(ratios.size());
  for (const double ratio : ratios) off.push_back(std::abs(ratio / scale - 1));
  std::nth_element(off.begin(), off.begin() + std::ptrdiff_t(off.size() / 2), off.end());
  learned.landmarks = ratios.size();
  learned.spread = off[off.size() / 2];
  if (!(learned.spread <= kMaxSpread)) return learned;
  learned.scale = scale;

  std::vector<Vec3> companions;
  for (const auto camera : request.companions) companions.push_back(solve.cameras[camera].center);
  const double min_cosine = std::cos(request.min_angle * kPi / 180);
  const auto& lens = solve.lens;
  parallel_work(request.rows, learned.nodes.size() * 64, [&](std::size_t row) {
    for (std::uint32_t column = 0; column < request.columns; ++column) {
      const double x = double(request.step + column * request.step);
      const double y = double(request.step + row * request.step);
      const Point raw{(x + .5) * request.scale_x, (y + .5) * request.scale_y};
      const auto model = model_depth(result, request, raw);
      const auto ideal = model ? tracking_lens_undistort(lens, raw) : std::nullopt;
      if (!ideal) continue;
      const double depth = *model * scale;
      const Vec3 direction{(ideal->x - lens.center.x) / lens.focal, (ideal->y - lens.center.y) / lens.focal, 1};
      const Vec3 offset = to_world(rotation, {direction[0] * depth, direction[1] * depth, depth});
      const Vec3 world{keyframe.center[0] + offset[0], keyframe.center[1] + offset[1], keyframe.center[2] + offset[2]};
      // The widest angle the window's cameras open on the point: how well its depth was observable.
      double widest = 1;
      for (const auto& center : companions) {
        const Vec3 other = world - center;
        const double cosine = dot(offset, other) / (length(offset) * length(other));
        widest = std::min(widest, cosine);
      }
      if (!(widest <= min_cosine)) continue;
      auto& node = learned.nodes[row * request.columns + column];
      node.position = {float(world[0]), float(world[1]), float(world[2])};
      node.depth = static_cast<float>(depth);
      node.angle = static_cast<float>(std::acos(std::clamp(widest, -1., 1.)) * 180 / kPi);
    }
  });
  return learned;
}
}  // namespace vecto::core
