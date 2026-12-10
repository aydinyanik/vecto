#pragma once
#include "vecto/core/julia_deformer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace vecto::core {
// Disposable modifier-local field. Cubic B-spline reconstruction of a coarse
// distance lattice removes sub-cell fractal detail before taking its gradient.
// Path evaluation memoizes at most 135^2 scalar samples (<143 KiB); standalone
// material/point queries compute the identical 4x4 stencil without allocating.
class JuliaPointMap final {
 public:
  JuliaPointMap(const BendIntent& intent, Rect scope, bool memoize = false)
      : value_(intent.julia), center_{scope.x + scope.width * .5, scope.y + scope.height * .5} {
    valid_ = intent.kind == DeformerKind::julia && std::isfinite(center_.x) &&
        std::isfinite(center_.y) && std::isfinite(scope.width) && std::isfinite(scope.height) &&
        scope.width > 0.0 && scope.height > 0.0;
    for (const auto property : kJuliaProperties)
      valid_ &= visit_julia_parameter(intent, property, [](double number, double low, double high) {
        return std::isfinite(number) && number >= low && number <= high;
      });
    if (!valid_) return;
    const double radius = .5 * std::min(scope.width, scope.height);
    unit_ = radius * value_.scale / 1.5;
    amount_ = radius * value_.strength;
    cell_ = .5 / value_.detail;
    if (memoize) {
      extent_ = static_cast<int>(std::ceil(4.0 / cell_)) + 3;
      side_ = extent_ * 2 + 1;
      samples_.assign(static_cast<std::size_t>(side_ * side_), -1.0);
    }
  }

  bool valid() const noexcept { return valid_; }

  Point map(Point point) const noexcept {
    if (!valid_ || amount_ == 0.0) return point;
    const Point z{(point.x - center_.x) / unit_, (point.y - center_.y) / unit_};
    const double radius = std::hypot(z.x, z.y);
    // All supported Julia sets lie inside this disk. Fade smoothly to identity
    // outside it, also bounding lattice indices for distant source geometry.
    if (!std::isfinite(radius) || radius >= 4.0) return point;
    const double x = z.x / cell_, y = z.y / cell_;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const auto wx = weights(x - ix), wy = weights(y - iy);
    const auto dx = derivatives(x - ix), dy = derivatives(y - iy);
    double distance{}, gx{}, gy{};
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 4; ++i) {
        const double sample = lattice(ix + i - 1, iy + j - 1);
        distance += sample * wx[i] * wy[j];
        gx += sample * dx[i] * wy[j] / cell_;
        gy += sample * wx[i] * dy[j] / cell_;
      }
    // A soft gradient normalization avoids singular directions at stationary
    // points and bounds displacement by |Strength| * half the shorter cage side.
    const double gain = amount_ * smooth(std::clamp(4.0 - radius, 0.0, 1.0)) *
        std::exp(-distance / value_.falloff) / std::sqrt(.25 + gx * gx + gy * gy);
    return {point.x - gx * gain, point.y - gy * gain};
  }

  bool needs_refinement(Point middle, double travel) const noexcept {
    if (!valid_ || amount_ == 0.0) return false;
    const double distance = std::hypot(middle.x - center_.x, middle.y - center_.y);
    if (distance - travel >= 4.0 * unit_) return false;
    // A source Bezier speed bound catches entire field crossings between probes.
    return travel > unit_ * cell_ * .25;
  }

 private:
  static double smooth(double t) noexcept { return t * t * (3.0 - 2.0 * t); }
  static std::array<double, 4> weights(double t) noexcept {
    const double t2 = t * t, t3 = t2 * t, u = 1.0 - t;
    return {u * u * u / 6.0, (3 * t3 - 6 * t2 + 4) / 6.0,
            (-3 * t3 + 3 * t2 + 3 * t + 1) / 6.0, t3 / 6.0};
  }
  static std::array<double, 4> derivatives(double t) noexcept {
    return {-.5 * (1 - t) * (1 - t), 1.5 * t * t - 2 * t,
            -1.5 * t * t + t + .5, .5 * t * t};
  }
  double distance_estimate(Point point) const noexcept {
    std::complex<double> z{point.x, point.y}, derivative{1.0, 0.0};
    const std::complex<double> c{value_.constant.x, value_.constant.y};
    constexpr int iterations = 24;
    for (int iteration = 0; iteration < iterations; ++iteration) {
      derivative *= 2.0 * z;
      z = z * z + c;
      const double squared_radius = std::norm(z);
      if (squared_radius <= 65536.0) continue;
      const double radius = std::sqrt(squared_radius);
      const double logarithm = std::log(radius);
      const double distance = radius * logarithm / std::max(std::abs(derivative), 1e-30);
      // Fade the last four iterations using continuous escape time, avoiding a
      // hard escaped/non-escaped cliff at the fixed calculation budget.
      const double remaining = iterations - iteration - 1 + std::log2(logarithm / std::log(256.0));
      return std::min(distance, 16.0) * smooth(std::clamp(remaining / 4.0, 0.0, 1.0));
    }
    return 0.0;
  }
  double lattice(int x, int y) const noexcept {
    if (samples_.empty()) return distance_estimate({x * cell_, y * cell_});
    auto& sample = samples_[static_cast<std::size_t>((y + extent_) * side_ + x + extent_)];
    if (sample < 0.0) sample = distance_estimate({x * cell_, y * cell_});
    return sample;
  }

  JuliaIntent value_;
  Point center_;
  double unit_{1.0}, amount_{}, cell_{1.0};
  int extent_{}, side_{};
  bool valid_{};
  mutable std::vector<double> samples_;
};
} // namespace vecto::core
