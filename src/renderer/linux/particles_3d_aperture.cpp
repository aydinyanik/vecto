#include "particles_3d_aperture.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace vecto::renderer::particles3d {
namespace {
constexpr double kMinimumAspect = 0.25;
constexpr double kStraight = 1e-4; // Curvature below which an arc is its chord
constexpr std::size_t kAngles = 4096;
} // namespace

ApertureShape aperture_shape(const core::CameraIntent& lens) noexcept {
  ApertureShape shape;
  const double aspect = std::clamp(lens.aperture_aspect, kMinimumAspect, 1 / kMinimumAspect);
  shape.squeeze_x = std::min(aspect, 1.);
  shape.squeeze_y = std::min(1 / aspect, 1.);
  const double k = std::clamp(lens.blade_curvature, 0., 1.);
  const double n = std::min(std::round(lens.aperture_blades), double(core::kCameraMaximumBlades));
  if (n >= 3 && k < 1) {
    const double half_sector = std::numbers::pi / n;
    const double a = std::cos(half_sector);
    const double m = a + (1 - a) * k;
    const double angle = lens.aperture_rotation * std::numbers::pi / 180;
    shape.sides = n;
    shape.cosine = std::cos(angle);
    shape.sine = std::sin(angle);
    shape.apothem = a;
    shape.middle = m;
    // The circle through both corners and the middle: h = (m^2 - 1) / (2 (m - a)).
    if (k > kStraight) shape.centre = -(1 - k) * (1 + m) / (2 * k);
  }
  return shape;
}

double aperture_gauge(const ApertureShape& shape, double x, double y) noexcept {
  x /= shape.squeeze_x;
  y /= shape.squeeze_y;
  const double distance = std::hypot(x, y);
  if (shape.sides == 0 || distance <= 0) return distance;
  // Rotation 0 has a corner pointing up the image (y runs down).
  const double tx = shape.cosine * x + shape.sine * y;
  const double ty = shape.cosine * y - shape.sine * x;
  const double sector = 2 * std::numbers::pi / shape.sides;
  const double theta = std::atan2(tx, -ty);
  const double c = std::cos(theta - sector * (std::floor(theta / sector) + .5));
  if (shape.centre == 0) return distance * c / shape.apothem;
  // The ray at angle phi from the side's middle meets the arc at rho, the positive root of
  // rho^2 - 2 h cos(phi) rho + q = 0; this form stays stable for a large |h|.
  const double h = shape.centre;
  const double q = shape.middle * (2 * h - shape.middle);
  return distance * (h * c - std::sqrt(h * h * c * c - q)) / q;
}

double aperture_radial(const ApertureShape& shape, double x, double y) noexcept {
  if (x == 0 && y == 0) y = -1;
  return std::hypot(x, y) / aperture_gauge(shape, x, y);
}

std::array<double, kApertureMoments> aperture_moments(const ApertureShape& shape) {
  std::array<double, kApertureMoments> moments{};
  const double step = 2 * std::numbers::pi / kAngles;
  for (std::size_t i = 0; i < kAngles; ++i) {
    const double theta = (double(i) + .5) * step;
    const double r = aperture_radial(shape, std::cos(theta), std::sin(theta));
    for (std::size_t k = 0; k < kApertureMoments; ++k) {
      const double t = double(k) / double(kApertureMoments - 1);
      moments[k] += std::pow(r, 2 - 2 * t) * step;
    }
  }
  return moments;
}

std::array<float, kApertureWords> aperture_block(const ApertureShape& shape) {
  std::array<float, kApertureWords> block{};
  block[0] = float(shape.sides);
  block[1] = float(shape.cosine);
  block[2] = float(shape.sine);
  block[3] = float(shape.squeeze_x);
  block[4] = float(shape.squeeze_y);
  block[5] = float(shape.apothem);
  block[6] = float(shape.middle);
  block[7] = float(shape.centre);
  const auto moments = aperture_moments(shape);
  for (std::size_t k = 0; k < kApertureMoments; ++k) block[8 + k] = float(moments[k]);
  return block;
}

ApertureSampler::ApertureSampler(const ApertureShape& shape) : shape_(shape), cumulative_(kAngles) {
  const double step = 2 * std::numbers::pi / kAngles;
  double total = 0;
  for (std::size_t i = 0; i < kAngles; ++i) {
    const double theta = (double(i) + .5) * step;
    const double r = aperture_radial(shape, std::cos(theta), std::sin(theta));
    total += .5 * r * r * step;
    cumulative_[i] = total;
  }
  for (auto& value : cumulative_) value /= total;
}

std::array<float, 2> ApertureSampler::point(double u, double v) const noexcept {
  const auto found = std::lower_bound(cumulative_.begin(), cumulative_.end(), u);
  const auto i = std::size_t(std::min<std::ptrdiff_t>(found - cumulative_.begin(), std::ptrdiff_t(kAngles - 1)));
  const double before = i ? cumulative_[i - 1] : 0;
  const double within = std::clamp((u - before) / std::max(cumulative_[i] - before, 1e-300), 0., 1.);
  const double theta = (double(i) + within) * 2 * std::numbers::pi / kAngles;
  const double x = std::cos(theta);
  const double y = std::sin(theta);
  const double radius = std::sqrt(std::clamp(v, 0., 1.)) * aperture_radial(shape_, x, y);
  return {float(radius * x), float(radius * y)};
}
} // namespace vecto::renderer::particles3d
