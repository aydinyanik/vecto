#pragma once

#include <algorithm>

namespace vecto::renderer {
// Zero-alpha light: a premultiplied pixel without coverage but with RGB, such as a glow
// in a premultiplied render or light spread past an edge. Normal compositing adds it, so
// color operations keep it too. Covered pixels (alpha above the effect's threshold) use
// their alpha exactly as before. Zero-alpha light is weighted by its brightest channel
// (at most one): it is graded instead of discarded and fades continuously to transparent
// black, so offsets never lift empty areas. Unpremultiply with the weight, apply the
// operation, then multiply the result by the same weight and keep the input alpha.
inline constexpr char kLightAlphaSksl[] = R"(
  float lightWeight(float4 c, float threshold) {
    return c.a > threshold ? c.a : max(c.a, clamp(max(max(c.r, c.g), c.b), 0.0, 1.0));
  }
  float lightWeight(float4 c) { return lightWeight(c, 0.0); }
  float3 lightStraight(float4 c, float threshold) {
    float w = lightWeight(c, threshold);
    return w > 0.0 ? c.rgb / w : float3(0.0);
  }
  float3 lightStraight(float4 c) { return lightStraight(c, 0.0); }
)";

// Host twin of lightWeight for CPU passes over premultiplied RGBA.
[[nodiscard]] inline float light_weight(float r, float g, float b, float a, float threshold = 0.0F) noexcept {
  return a > threshold ? a : std::max(a, std::clamp(std::max({r, g, b}), 0.0F, 1.0F));
}
}  // namespace vecto::renderer
