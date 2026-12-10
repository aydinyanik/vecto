#pragma once

#include "vecto/core/document_value_types.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace vecto::core {

// Row-major homogeneous mapping. Affine authored transforms retain their
// existing type; only evaluated perspective mappings use this representation.
struct ProjectiveTransform final {
  std::array<double, 9> coefficients{1, 0, 0, 0, 1, 0, 0, 0, 1};
  [[nodiscard]] std::optional<Point> map(Point point) const noexcept {
    const auto& m = coefficients;
    const double w = m[6] * point.x + m[7] * point.y + m[8];
    const double bound = std::abs(m[6] * point.x) + std::abs(m[7] * point.y) + std::abs(m[8]);
    if (!std::isfinite(w) || std::abs(w) <= 1e-10 * std::max(1.0, bound)) return {};
    const Point result{(m[0] * point.x + m[1] * point.y + m[2]) / w,
                       (m[3] * point.x + m[4] * point.y + m[5]) / w};
    if (!std::isfinite(result.x) || !std::isfinite(result.y) ||
        std::abs(result.x) > 1e8 || std::abs(result.y) > 1e8) return {};
    return result;
  }
  [[nodiscard]] std::optional<Point> differential(Point point, Point vector) const noexcept {
    const auto mapped = map(point);
    if (!mapped) return {};
    const auto& m = coefficients;
    const double w = m[6] * point.x + m[7] * point.y + m[8];
    const double dw = m[6] * vector.x + m[7] * vector.y;
    const Point result{(m[0] * vector.x + m[1] * vector.y - mapped->x * dw) / w,
                       (m[3] * vector.x + m[4] * vector.y - mapped->y * dw) / w};
    return std::isfinite(result.x) && std::isfinite(result.y) ? std::optional{result} : std::nullopt;
  }
  [[nodiscard]] bool in_front(Point point) const noexcept {
    const auto& m = coefficients;
    return m[6] * point.x + m[7] * point.y + m[8] > 1e-8;
  }
  [[nodiscard]] std::optional<ProjectiveTransform> inverted() const noexcept {
    const auto& a = coefficients;
    ProjectiveTransform result{{
        a[4]*a[8]-a[5]*a[7], a[2]*a[7]-a[1]*a[8], a[1]*a[5]-a[2]*a[4],
        a[5]*a[6]-a[3]*a[8], a[0]*a[8]-a[2]*a[6], a[2]*a[3]-a[0]*a[5],
        a[3]*a[7]-a[4]*a[6], a[1]*a[6]-a[0]*a[7], a[0]*a[4]-a[1]*a[3]}};
    const double determinant = a[0]*result.coefficients[0] + a[1]*result.coefficients[3] + a[2]*result.coefficients[6];
    double scale{};
    for (const double number : result.coefficients) scale = std::max(scale, std::abs(number));
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1e-12 * std::max(1.0, scale)) return {};
    for (auto& number : result.coefficients) number /= determinant;
    return result;
  }
  friend bool operator==(const ProjectiveTransform&, const ProjectiveTransform&) = default;
};

inline ProjectiveTransform compose(ProjectiveTransform outer, ProjectiveTransform inner) noexcept {
  ProjectiveTransform result;
  for (unsigned row = 0; row < 3; ++row) for (unsigned column = 0; column < 3; ++column) {
    auto& value = result.coefficients[row * 3 + column];
    value = 0;
    for (unsigned k = 0; k < 3; ++k) value += outer.coefficients[row * 3 + k] * inner.coefficients[k * 3 + column];
  }
  return result;
}

} // namespace vecto::core
