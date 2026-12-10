#include "skia_swirl.hpp"
#include "skia_profile_lut.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_render_caches.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include <cmath>
#include <array>
#include <cstdio>
#include <numbers>

namespace vecto::renderer::detail {
sk_sp<SkShader> swirl_shader(const core::EvaluatedEffect& effect, core::Rect bounds,
    core::Rect source, double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input) {
  static const auto runtime = [] {
    const auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader image;
      uniform shader strength;
      uniform shader remap;
      uniform float2 center;
      uniform float radius;
      uniform int antialias;
      float2 samplePosition(float2 p) {
        float2 d = p - center;
        float distance = length(d) / radius;
        if (distance >= 1) return p;
        float falloff = remap.eval(float2(.5 + clamp(distance, 0, 1)*1023, .5)).r;
        // Inverse of Twist: positive authored strength rotates clockwise in
        // owner-local (Y-down) coordinates. Sample fields before distortion.
        float angle = -strength.eval(p).r * falloff;
        if (angle == 0) return p;
        return center + float2(cos(angle)*d.x - sin(angle)*d.y,
                               sin(angle)*d.x + cos(angle)*d.y);
      }
      half4 main(float2 p) {
        if (antialias == 0 || strength.eval(p).r == 0 || length(p-center) >= radius)
          return image.eval(samplePosition(p));
        return (image.eval(samplePosition(p+float2(-.25,-.25))) +
                image.eval(samplePosition(p+float2( .25,-.25))) +
                image.eval(samplePosition(p+float2(-.25, .25))) +
                image.eval(samplePosition(p+float2( .25, .25)))) * .25;
      }
    )"));
    if (!result.effect) std::fprintf(stderr, "Swirl shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!effect.swirl_source_bounds.empty()) source = effect.swirl_source_bounds;
  if (!runtime || !input || source.empty() || scale <= 0) return nullptr;
  const auto& s = effect.swirl;
  const auto strength = effect_parameter(effect, "swirl.strength", s.strength, bounds, scale, std::numbers::pi / 180.);
  const auto remap = profile_lut_shader(s.remap, [](double x) { return 1 - x*x*(3 - 2*x); });
  if (!strength || !remap) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  builder.child("strength") = strength;
  builder.child("remap") = remap;
  builder.uniform("center") = SkV2{float((source.x + source.width / 2 + s.center_x - bounds.x) * scale),
      float((source.y + source.height / 2 + s.center_y - bounds.y) * scale)};
  builder.uniform("radius") = float(s.distance * scale);
  builder.uniform("antialias") = quality == core::EvaluationQuality::interactive ? 0 : 1;
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
