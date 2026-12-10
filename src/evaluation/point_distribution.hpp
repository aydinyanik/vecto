#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core {
struct ReferencePolyline {
  std::vector<Point> points;
  bool closed{};
  FillRule rule{FillRule::non_zero};
  std::size_t group{};
  std::vector<double> lengths{};
  std::vector<Point> anchors{};
};
std::vector<ReferencePolyline> flatten_point_reference(std::span<const DrawItem> items,
    AffineTransform inverse,EvaluationQuality quality);
double point_reference_area(std::span<const ReferencePolyline>);
bool point_reference_contains(std::span<const ReferencePolyline>,Point);
}
