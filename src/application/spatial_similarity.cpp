#include "spatial_similarity.hpp"

#include "vecto/core/solved_camera.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace vecto::core {

bool same_spatial_matrix(const SpatialMatrix& a, const SpatialMatrix& b) noexcept {
  double magnitude{};
  double difference{};
  for (std::size_t i = 0; i < 12; ++i) {
    magnitude = std::max(magnitude, std::abs(a.m[i]));
    difference = std::max(difference, std::abs(a.m[i] - b.m[i]));
  }
  return difference <= 1e-9 * (1 + magnitude);
}

std::optional<TransformIntent> spatial_similarity_transform(const SpatialMatrix& local) {
  TransformIntent transform;
  transform.spatial.enabled = true;
  if (same_spatial_matrix(local, SpatialMatrix{})) return transform;

  // The uniform scale: the mean length of the linear part's columns.
  double square{};
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t r = 0; r < 3; ++r) {
      square += local.m[r * 4 + c] * local.m[r * 4 + c];
    }
  }
  const double scale = std::sqrt(square / 3);
  if (!(scale > 1e-12) || !std::isfinite(scale)) return std::nullopt;

  std::array<double, 9> rotation{};
  for (std::size_t r = 0; r < 3; ++r) {
    for (std::size_t c = 0; c < 3; ++c) {
      rotation[r * 3 + c] = local.m[r * 4 + c] / scale;
    }
  }
  const auto euler = solved_euler(rotation, nullptr);
  transform.position = {local.m[3], local.m[7]};
  transform.spatial.position_z = local.m[11];
  transform.spatial.rotation_x = euler[0];
  transform.spatial.rotation_y = euler[1];
  transform.rotation = euler[2];
  transform.scale = {scale, scale};
  transform.spatial.scale_z = scale;
  // Exact only when the channels compose to the placement: a shear or a mirror does not.
  if (!same_spatial_matrix(spatial_matrix(transform), local)) return std::nullopt;
  return transform;
}

}  // namespace vecto::core
