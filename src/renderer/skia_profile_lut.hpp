#pragma once
#include "include/core/SkRefCnt.h"
#include <vector>
class SkShader;
namespace vecto::core { struct SplineProfilePoint; }
namespace vecto::renderer::detail {
// 1024 x 1 raw float lookup of a spline profile over [0, 1]. Evaluate it at
// float2(.5 + x*1023, .5) and read .r. Profiles that do not evaluate use `fallback`.
// Up to eight lookups are retained in the render caches.
[[nodiscard]] sk_sp<SkShader> profile_lut_shader(const std::vector<core::SplineProfilePoint>&,
    double (*fallback)(double));
}
