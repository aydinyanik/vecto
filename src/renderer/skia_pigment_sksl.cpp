#include "skia_pigment_sksl.hpp"
#include "raster/paint_pigment.hpp"
#include <array>

namespace vecto::renderer {

const char kPigmentSksl[] = R"(
  uniform float4 pigmentBasesA[38]; uniform float4 pigmentBasesB[38]; uniform float4 pigmentRgbY[38];
  uniform float minimumReflectance;
  void pigmentBases(float3 v, out float4 low, out float4 high) {
    float white = min(v.r, min(v.g, v.b)); float3 r = v - white;
    low = float4(white, min(r.g, r.b), min(r.r, r.b), min(r.r, r.g));
    high = float4(max(0, min(r.r - r.b, r.r - r.g)), max(0, min(r.g - r.b, r.g - r.r)), max(0, min(r.b - r.r, r.b - r.g)), 0);
  }
)";

namespace {
struct PigmentUniforms final { std::array<float, 38 * 4> bases_a{}, bases_b{}, rgb_y{}; float minimum{}; };
const PigmentUniforms& pigment_uniforms() {
  static const PigmentUniforms result = [] {
    const auto& tables = core::paint_pigment::spectral_tables();
    PigmentUniforms out;
    for (std::size_t i = 0; i < 38; ++i)
      for (std::size_t c = 0; c < 4; ++c) {
        out.bases_a[i * 4 + c] = tables.bases[i][c];
        out.bases_b[i * 4 + c] = c < 3 ? tables.bases[i][4 + c] : 0.0F;
        out.rgb_y[i * 4 + c] = tables.rgb_luminance[i][c];
      }
    out.minimum = tables.minimum_reflectance;
    return out;
  }();
  return result;
}
}  // namespace

void set_pigment_uniforms(SkRuntimeShaderBuilder& builder) {
  const auto& pigment = pigment_uniforms();
  builder.uniform("pigmentBasesA").set(pigment.bases_a.data(), int(pigment.bases_a.size()));
  builder.uniform("pigmentBasesB").set(pigment.bases_b.data(), int(pigment.bases_b.size()));
  builder.uniform("pigmentRgbY").set(pigment.rgb_y.data(), int(pigment.rgb_y.size()));
  builder.uniform("minimumReflectance") = pigment.minimum;
}

}  // namespace vecto::renderer
