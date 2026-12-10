#pragma once
#include "vecto/core/document_primitives.hpp"
#include <array>

namespace vecto::geometry {
// Interpolate samples at source parameters 0, 1/4, 3/4 and 1. Callers own
// subdivision and independent error probes; this is not a mapped-handle shortcut.
[[nodiscard]] inline std::array<core::Point,4> interpolate_cubic_quarters(
    core::Point p0, core::Point q1, core::Point q3, core::Point p1) noexcept {
  const auto controls=[](double a,double b,double c,double d) {
    const double x=64*b-27*a-d,y=64*c-a-27*d;
    return std::array{(3*x-y)/72,(3*y-x)/72};
  };
  const auto x=controls(p0.x,q1.x,q3.x,p1.x),y=controls(p0.y,q1.y,q3.y,p1.y);
  return {p0,core::Point{x[0],y[0]},core::Point{x[1],y[1]},p1};
}
} // namespace vecto::geometry
