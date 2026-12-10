#pragma once
#include "image_trace_internal.hpp"

namespace vecto::geometry::image_trace_detail {
struct Segment final {
  core::Point start, control1, control2, end;
  bool line{};
};
struct Chain final {
  std::vector<core::Point> points;
  struct Crossing final { core::Point position; double tolerance{}, uncertainty{}; };
  std::vector<Crossing> crossings;
  bool closed{};
  std::vector<Segment> fitted;
};
struct BoundarySample final {
  core::Point position;
  double error{}, uncertainty{};
  std::size_t edge{};
  bool corner{};
};
std::vector<BoundarySample> reconstruct_chain(Chain&, double corner_angle);
core::Point boundary_tangent(const std::vector<BoundarySample>&, std::size_t index,
                             bool backwards, bool closed);
void fit_chain(Chain&, double corner_angle);
} // namespace vecto::geometry::image_trace_detail
