#include "skia_noise_field_parameter.hpp"
#include "skia_scene_draw_internal.hpp"
#include "vecto/core/evaluated_noise_field.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "include/effects/SkRuntimeEffect.h"
#include <cstdio>

namespace vecto::renderer::detail {
sk_sp<SkShader> noise_field_parameter_shader(const core::EvaluatedNoiseFieldParameter& parameter,
    core::Rect bounds, double scale, double multiplier) {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(R"(
      uniform shader signal;
      uniform int valueMode, blend;
      uniform float low, high, strength, base, neutral, minimum, maximum, multiplier;
      float operation(float current, float operand) {
        if (blend == 0) return current + operand;
        if (blend == 1) return current - operand;
        if (blend == 2) return current * operand;
        if (blend == 3) return abs(operand) > 1e-12 ? current / operand : current;
        if (blend == 4) return min(current, operand);
        if (blend == 5) return max(current, operand);
        if (blend == 6) return abs(current - operand);
        if (blend == 7) return current + operand - 2 * current * operand;
        if (blend == 8) return operand;
        if (blend == 9) return (current + operand) * 0.5;
        return pow(current, operand);
      }
      float4 main(float2 p) {
        float s = clamp(float(signal.eval(p).r), 0, 1);
        float result = valueMode != 0 ? base + strength * (operation(base, mix(low, high, s)) - base)
            : neutral + (base - neutral) * clamp(1 + strength * (operation(1, s) - 1), 0, 1);
        return float4(clamp(result, minimum, maximum) * multiplier, 0, 0, 1);
      }
    )"));
    if (!result.effect) std::fprintf(stderr, "Noise Field shader: %s\n", result.errorText.c_str());
    return result.effect;
  }();
  if (!effect || scale <= 0) return {};
  // FX pixels to owner-local coordinates, then the Field's own noise mapping. Final
  // quality keeps every authored octave, as the CPU map does.
  const core::AffineTransform pixels{1 / scale, 0, 0, 1 / scale, bounds.x, bounds.y};
  auto signal = scalar_noise_shader(parameter.noise, core::compose(parameter.owner_to_noise, pixels),
      core::EvaluationQuality::final);
  if (!signal) return {};
  SkRuntimeShaderBuilder builder(effect);
  builder.child("signal") = std::move(signal);
  builder.uniform("valueMode") = parameter.value ? 1 : 0;
  builder.uniform("blend") = int(parameter.blend);
  builder.uniform("low") = float(parameter.low); builder.uniform("high") = float(parameter.high);
  builder.uniform("strength") = float(parameter.strength); builder.uniform("base") = float(parameter.base);
  builder.uniform("neutral") = float(parameter.neutral); builder.uniform("minimum") = float(parameter.minimum);
  builder.uniform("maximum") = float(parameter.maximum); builder.uniform("multiplier") = float(multiplier);
  return builder.makeShader();
}
}  // namespace vecto::renderer::detail
