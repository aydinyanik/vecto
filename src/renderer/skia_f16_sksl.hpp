#pragma once

namespace vecto::renderer {
// Rounds to the nearest F16 value before the store: GPUs may convert by
// truncating toward zero, so state rewritten pass after pass would carry that
// bias as a smooth, growing error. An exactly representable value converts exactly.
inline constexpr char kNearestF16Sksl[] = R"(
  float3 nearest(float3 v) {
    float3 a = abs(v);
    float3 e = max(floor(log2(max(a, float3(6e-8)))), float3(-14));
    e += step(exp2(e + 1), a) - step(a, exp2(e) * 0.999);
    float3 ulp = exp2(max(e, float3(-14)) - 10);
    return sign(v) * floor(a / ulp + 0.5) * ulp;
  }
  float4 nearest(float4 v) { return float4(nearest(v.rgb), nearest(float3(v.a)).x); }
)";
}  // namespace vecto::renderer
