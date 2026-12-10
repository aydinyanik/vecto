#pragma once
#include "vecto/core/spatial.hpp"
#include <cmath>

namespace vecto::core::particle_math {
inline SpatialPoint add(SpatialPoint a, SpatialPoint b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline SpatialPoint sub(SpatialPoint a, SpatialPoint b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline SpatialPoint mul(SpatialPoint a, double b) { return {a.x*b,a.y*b,a.z*b}; }
inline double dot(SpatialPoint a, SpatialPoint b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline SpatialPoint cross(SpatialPoint a, SpatialPoint b) {
  return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline double length(SpatialPoint a) { return std::sqrt(dot(a,a)); }
inline SpatialPoint unit(SpatialPoint a, SpatialPoint fallback = {1,0,0}) {
  const double n=length(a);return n>1e-15?mul(a,1/n):fallback;
}
inline bool finite(SpatialPoint p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
} // namespace vecto::core::particle_math
