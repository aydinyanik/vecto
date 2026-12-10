#include "skia_flow_analysis.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>
#include <string>
namespace vecto::renderer::detail {
namespace {
// Structure analysis is bounded independently of the linear, extended-range
// colors accumulated by the final pass. Transparent pixels contribute no signal;
// zero-alpha light counts by its light weight.
constexpr auto tensor_source = R"(
  uniform shader inputImage;
  float3 signal(float2 p) {
    float4 c = float4(inputImage.eval(p));
    float3 rgb = lightStraight(c, 0.00001);
    return rgb / (1 + abs(rgb)) * lightWeight(c, 0.00001);
  }
  float4 main(float2 p) {
    float3 a = signal(p + float2(-1,-1)), b = signal(p + float2(0,-1));
    float3 c = signal(p + float2(1,-1)), d = signal(p + float2(-1,0));
    float3 f = signal(p + float2(1,0)), g = signal(p + float2(-1,1));
    float3 h = signal(p + float2(0,1)), i = signal(p + float2(1,1));
    float3 dx = (c + 2*f + i - a - 2*d - g) * 0.125;
    float3 dy = (g + 2*h + i - a - 2*b - c) * 0.125;
    return float4(dot(dx,dx), dot(dy,dy), dot(dx,dy), 1);
  }
)";
}
sk_sp<SkRuntimeEffect> image_structure_tensor_runtime() {
  static const auto runtime = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString((std::string(kLightAlphaSksl) + tensor_source).c_str()));
    if (!result.effect) std::fprintf(stderr, "Image flow analysis: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  return runtime;
}
}
