#include "skia_effect_opacity.hpp"
#include "skia_effect_parameter.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <stdexcept>

namespace vecto::renderer::detail {
void apply_effect_opacity(SkSurface& surface, const sk_sp<SkImage>& input,
    const core::EvaluatedEffect& effect, core::Rect bounds, double raster_scale) {
  const bool mapped = std::ranges::any_of(effect.parameter_maps, [](const auto& map) { return map.property == "opacity"; });
  // Protect Alpha (Blur FX): the blurred colors keep the input's alpha, so the blur
  // never spreads coverage past or into the source's transparent areas.
  const bool protect_alpha = effect.blur_protect_alpha &&
      core::effect_category(effect.type) == core::EffectCategory::blur;
  if (!protect_alpha && !mapped && effect.opacity >= 1) return;
  static const auto runtime = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader original; uniform shader completed; uniform shader amount;
    uniform int protectAlpha;
    float4 main(float2 p) {
      float4 source = original.eval(p);
      float4 result = completed.eval(p);
      if (protectAlpha != 0) {
        // Unpremultiply the blurred color and give it the source alpha. Where the
        // blur left no coverage, the source color stays.
        float3 color = result.a > 1.0 / 4096.0 ? result.rgb / result.a
            : (source.a > 0.0 ? source.rgb / source.a : float3(0));
        result = float4(color * source.a, source.a);
      }
      return mix(source, result, clamp(amount.eval(p).r, 0, 1));
    }
  )")).effect;
  if (!runtime) throw std::runtime_error("FX opacity compositor unavailable");
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("original") = input ? input->makeShader(SkSamplingOptions{}) : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("completed") = surface.makeImageSnapshot()->makeShader(SkSamplingOptions{});
  builder.child("amount") = effect_parameter(effect,"opacity",effect.opacity,bounds,raster_scale);
  builder.uniform("protectAlpha") = protect_alpha ? 1 : 0;
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
  surface.getCanvas()->drawPaint(paint);
}
}
