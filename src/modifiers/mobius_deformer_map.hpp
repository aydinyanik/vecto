#pragma once
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <complex>

namespace vecto::core {
inline bool mobius_is_identity(const MobiusIntent& value) noexcept {
  const auto& p = value.coefficients;
  return value.strength == 0.0 ||
      (p[1] == Point{} && p[2] == Point{} && p[0] == p[3] && p[0] != Point{});
}

// Prepared once per path. Geometry and attached material use this same map.
class MobiusPointMap final {
 public:
  MobiusPointMap(const BendIntent& intent, Rect scope) noexcept
      : center_{scope.x + scope.width * 0.5, scope.y + scope.height * 0.5},
        unit_(std::min(scope.width, scope.height) * 0.5),
        strength_(intent.mobius.strength), limit_(intent.mobius.pole_limit),
        identity_(mobius_is_identity(intent.mobius)) {
    double magnitude = 0.0;
    for (const auto p : intent.mobius.coefficients) {
      if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
      magnitude = std::max(magnitude, std::hypot(p.x, p.y));
    }
    if (!(magnitude > 0.0) || !std::isfinite(magnitude) || !(unit_ > 0.0) ||
        !std::isfinite(unit_) || !std::isfinite(center_.real()) ||
        !std::isfinite(center_.imag()) || !std::isfinite(strength_) ||
        strength_ < 0.0 || strength_ > 1.0 || !std::isfinite(limit_) ||
        limit_ < 0.001 || limit_ > 1.0) return;
    // Common complex scaling must not change the projective transformation.
    for (std::size_t i = 0; i < p_.size(); ++i) {
      const auto p = intent.mobius.coefficients[i];
      p_[i] = Complex{p.x / magnitude, p.y / magnitude};
    }
    determinant_ = p_[0] * p_[3] - p_[1] * p_[2];
    valid_ = determinant_ != Complex{};
  }

  bool valid() const noexcept { return valid_; }

  Point map(Point point) const noexcept {
    if (identity_ || !valid_) return point;
    // Isotropic modifier-local coordinates preserve angles in rectangular cages.
    const Complex z = (Complex{point.x, point.y} - center_) / unit_;
    const Complex denominator = p_[2] * z + p_[3];
    Complex w;
    if (p_[2] == Complex{} || std::abs(denominator) >= std::abs(p_[2]) * limit_) {
      w = (p_[0] * z + p_[1]) / denominator;
    } else {
      // Exact outside the pole disk; continuous finite linear continuation inside.
      // Writing w=a/c + (bc-ad)/c²/(z+d/c) also handles the pole itself.
      const Complex delta = denominator / p_[2];
      w = p_[0] / p_[2] - (determinant_ / p_[2] / p_[2]) *
          std::conj(delta / limit_) / limit_;
    }
    const Complex mapped = center_ + unit_ * Complex{
        std::lerp(z.real(), w.real(), strength_), std::lerp(z.imag(), w.imag(), strength_)};
    return {mapped.real(), mapped.imag()};
  }

  bool needs_refinement(Point midpoint, double travel, double tolerance) const noexcept {
    if (identity_ || !valid_ || p_[2] == Complex{}) return false;
    const Complex z = (Complex{midpoint.x, midpoint.y} - center_) / unit_;
    const double distance = std::abs((p_[2] * z + p_[3]) / p_[2]);
    const double normalized_travel = travel / unit_;
    // A derivative bound on the source prevents missing a pole between probes.
    if (normalized_travel > 0.25 * std::max(limit_, distance)) return true;
    if (std::abs(distance - limit_) > normalized_travel) return false;
    // Resolve collinear extrema at the continuation boundary as well as curvature.
    const double gain = std::lerp(1.0,
        std::abs(determinant_ / p_[2] / p_[2]) / (limit_ * limit_), strength_);
    return travel * gain > tolerance;
  }

 private:
  using Complex = std::complex<double>;
  std::array<Complex, 4> p_{};
  Complex center_, determinant_{};
  double unit_, strength_, limit_;
  bool identity_{}, valid_{};
};
} // namespace vecto::core
