#pragma once
#include "point_distribution.hpp"
#include "effector_field_evaluator.hpp"

namespace vecto::core::circle_packing_detail {
struct Circle {
  Point center;
  double radius{}, tangent{}, boundary_distance{};
  std::uint32_t identity{};
  std::uint32_t nesting_level{};
};
struct Boundary {
  std::vector<ReferencePolyline> contours;
  Rect bounds;
  // Flattening is final-quality in local units; this guard keeps circles inside
  // the original curve on both concave and convex contour portions.
  double tolerance{.051};
};
double random_unit(std::uint32_t seed, std::uint32_t index, std::uint32_t channel = 0);
double field_value(const FieldStackSampler&, const GenerateModifierIntent&, Point, std::uint32_t);
Boundary make_boundary(std::span<const DrawItem>, AffineTransform inverse);
std::optional<Circle> contained_circle(const Boundary&, Point center, double radius,
    double margin, std::uint32_t identity);
std::vector<Circle> apollonian(const Boundary&, const GenerateModifierIntent&);
std::vector<Circle> pack(const Boundary&, const GenerateModifierIntent&,
    const FieldStackSampler& radius, const FieldStackSampler& mask);
} // namespace vecto::core::circle_packing_detail
