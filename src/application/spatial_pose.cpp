#include "spatial_pose.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
double dot(SpatialPoint a, SpatialPoint b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
}  // namespace

SpatialPoint spatial_direction(const SpatialMatrix& m, SpatialPoint v) noexcept {
  return {m.m[0] * v.x + m.m[1] * v.y + m.m[2] * v.z, m.m[4] * v.x + m.m[5] * v.y + m.m[6] * v.z,
          m.m[8] * v.x + m.m[9] * v.y + m.m[10] * v.z};
}

std::optional<LocalRotation> local_rotation(const SpatialMatrix& above,
                                            const std::array<SpatialPoint, 3>& axes) noexcept {
  // Local rotation columns: the axes seen from the parent's frame.
  std::array<SpatialPoint, 3> columns;
  for (std::size_t i = 0; i < 3; ++i) {
    columns[i] = spatial_direction(above, axes[i]);
    const double length = std::sqrt(dot(columns[i], columns[i]));
    if (!(length > 1e-12)) return std::nullopt;
    columns[i] = {columns[i].x / length, columns[i].y / length, columns[i].z / length};
  }
  if (std::abs(dot(columns[0], columns[1])) > 1e-6 || std::abs(dot(columns[1], columns[2])) > 1e-6 ||
      std::abs(dot(columns[0], columns[2])) > 1e-6)
    return std::nullopt;  // A sheared parent cannot hold these axes.
  // R = Rz(z) Ry(y) Rx(x): R20 = -sin y, R21 = cos y sin x, R22 = cos y cos x.
  const double r00 = columns[0].x, r10 = columns[0].y, r20 = columns[0].z;
  const double r01 = columns[1].x, r11 = columns[1].y, r21 = columns[1].z, r22 = columns[2].z;
  const double degrees = 180 / std::numbers::pi;
  LocalRotation result;
  result.rotation_y = std::asin(std::clamp(-r20, -1.0, 1.0)) * degrees;
  if (std::abs(r20) < 1 - 1e-9) {
    result.rotation_x = std::atan2(r21, r22) * degrees;
    result.rotation = std::atan2(r10, r00) * degrees;
  } else {
    result.rotation_x = 0;
    result.rotation = std::atan2(-r01, r11) * degrees;
  }
  // Snap rounding noise so placements write clean angles.
  for (auto* angle : {&result.rotation, &result.rotation_x, &result.rotation_y})
    if (std::abs(*angle - std::round(*angle)) < 1e-9) *angle = std::round(*angle) + 0.0;
  return result;
}

std::optional<TransformIntent> pose_in_parent(const SpatialMatrix& above, const TransformIntent& pose) noexcept {
  const auto board_pose = spatial_matrix(pose);
  const auto rotation = local_rotation(above, {spatial_direction(board_pose, {1, 0, 0}),
                                               spatial_direction(board_pose, {0, 1, 0}),
                                               spatial_direction(board_pose, {0, 0, 1})});
  if (!rotation) return std::nullopt;
  TransformIntent transform;
  transform.spatial.enabled = true;
  transform.rotation = rotation->rotation;
  transform.spatial.rotation_x = rotation->rotation_x;
  transform.spatial.rotation_y = rotation->rotation_y;
  const auto origin = above.map(board_pose.map({0, 0, 0}));
  const auto at_zero = spatial_matrix(transform).map({0, 0, 0});
  transform.position = {origin.x - at_zero.x, origin.y - at_zero.y};
  transform.spatial.position_z = origin.z - at_zero.z;
  return transform;
}

}  // namespace vecto::core
