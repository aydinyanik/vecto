// The shared height gradient (skia_height_gradient.hpp), smoothed by Radius.
sk_sp<SkShader> normal_map_shader(SkSurface& target, const core::EvaluatedEffect& effect,
    double scale, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const auto runtime = effect_field_runtime((std::string(kLightAlphaSksl) + kColorAdjustmentMath + R"(
    uniform shader image;
    uniform shader gradients;
    uniform float slopeScale;
    uniform float ySign;
    uniform int normalizeOutput;
    half4 main(float2 p) {
      float4 color = image.eval(p);
      float weight = lightWeight(color);
      if (weight <= 0) return half4(0);
      float2 slope = float2(gradients.eval(p).rg) * slopeScale;
      // Raster Y points down. OpenGL tangent Y points up; DirectX flips it.
      float3 normal = float3(-slope.x, slope.y * ySign, 1);
      if (normalizeOutput != 0) normal = normalize(normal);
      float3 encoded = clamp(normal * .5 + .5, 0, 1);
      // The renderer is linear-light. Decode data RGB so display/export encoding
      // restores the expected 0.5, 0.5, 1 flat-normal values, not 0.735, 0.735, 1.
      float3 rgb = float3(decode(encoded.r), decode(encoded.g), decode(encoded.b));
      return half4(rgb * weight, color.a);
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  const auto& value = effect.normal_map;
  const auto image = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{SkFilterMode::kLinear});
  const auto gradient_image = smoothed_height_gradient(target, input, int(value.source), value.radius * scale, metrics);
  if (!gradient_image) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = image;
  builder.child("gradients") = gradient_image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{SkFilterMode::kLinear});
  builder.uniform("slopeScale") = float(value.strength * scale);
  builder.uniform("ySign") = value.convention == core::NormalMapConvention::opengl ? 1.f : -1.f;
  builder.uniform("normalizeOutput") = int(value.normalize);
  return builder.makeShader();
}
