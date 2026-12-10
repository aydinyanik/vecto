sk_sp<SkShader> radial_blur_shader(
    const core::EvaluatedEffect& effect, core::Rect effect_bounds,
    core::Rect source_bounds, double raster_scale,
    core::EvaluationQuality quality, const sk_sp<SkImage>& input_image) {
  const double support = field_support(effect, "radial_blur_distance", effect.radial_blur_distance);
  if (support <= 0.0 || !input_image) return nullptr;
  static const sk_sp<SkRuntimeEffect> runtime = [] {
    static constexpr char source[] = R"(
      uniform shader inputImage;
      uniform float2 sourceCenter;
      uniform float2 sourceHalfSize;
      uniform shader distanceField;
      uniform shader centerXField;
      uniform shader centerYField;
      uniform int mode;
      uniform int sharp;
      uniform int tapRadius;
      half4 main(float2 p) {
        float blurDistance = distanceField.eval(p).r;
        half4 original = inputImage.eval(p);
        if (blurDistance <= 0.0) return original;
        float2 centerOffset = float2(centerXField.eval(p).r, centerYField.eval(p).r);
        float2 center = sourceCenter + centerOffset;
        // Normalize Spin by the furthest source corner, never by FX padding.
        float maximumRadius = length(sourceHalfSize + abs(centerOffset));
        float2 offset = p - center;
        float radius = length(offset);
        if (radius <= 0.001) return original;
        float4 accumulated = float4(0.0);
        float totalWeight = 0.0;
        float4 ray = float4(0.0);
        float rayLuminance = 0.0;
        // Stable stratification avoids coherent repeated-edge bands.
        float jitter = fract(sin(dot(floor(p), float2(12.9898, 78.233))) * 43758.5453);
        for (int tap = -128; tap <= 128; ++tap) {
          if (tap >= -tapRadius && tap <= tapRadius) {
            float symmetric = clamp((float(tap) + (jitter - 0.5) * 0.75) /
                                    float(tapRadius), -1.0, 1.0);
            float weight = exp(-4.5 * symmetric * symmetric);
            float2 samplePoint = p;
            if (mode == 0) {
              float angle = symmetric * blurDistance / max(maximumRadius, 0.001);
              float cosine = cos(angle);
              float sine = sin(angle);
              samplePoint = center + float2(offset.x * cosine - offset.y * sine,
                                            offset.x * sine + offset.y * cosine);
            } else {
              float position = (float(tap + tapRadius) + jitter) / float(tapRadius * 2 + 1);
              // Never cross the origin: doing so samples the opposite edge and
              // punches a pinwheel-shaped transparency artifact into flat fills.
              samplePoint -= offset / radius * (position * min(blurDistance, radius));
              weight = sharp != 0 ? 1.0 - smoothstep(0.0, 1.0, position)
                                 : exp(-2.0 * position * position);
            }
            float4 sampleColor = inputImage.eval(samplePoint) * weight;
            if (sharp != 0) {
              // Select a whole premultiplied color, preserving its hue. Coverage
              // breaks luminance ties so dark artwork also produces rays.
              float luminance = max(dot(sampleColor.rgb, float3(0.2126, 0.7152, 0.0722)), 0.0);
              if (luminance > rayLuminance ||
                  (luminance == rayLuminance && sampleColor.a > ray.a)) {
                ray = sampleColor;
                rayLuminance = luminance;
              }
            } else {
              accumulated += sampleColor;
              totalWeight += weight;
            }
          }
        }
        // Sharp retains the source silhouette over either arc or ray samples.
        if (sharp != 0) return original + ray * (1.0 - original.a);
        return totalWeight > 0.0 ? accumulated / totalWeight : original;
      }
    )";
    auto compiled = SkRuntimeEffect::MakeForShader(SkString(source));
    if (!compiled.effect)
      std::fprintf(stderr, "Radial Blur shader compilation failed: %s\n", compiled.errorText.c_str());
    return std::move(compiled.effect);
  }();
  if (!runtime) return nullptr;

  const std::array<float, 2> center{
      static_cast<float>((source_bounds.x + source_bounds.width * 0.5 - effect_bounds.x) * raster_scale),
      static_cast<float>((source_bounds.y + source_bounds.height * 0.5 - effect_bounds.y) * raster_scale)};
  const std::array<float, 2> half_size{
      static_cast<float>(source_bounds.width * 0.5 * raster_scale),
      static_cast<float>(source_bounds.height * 0.5 * raster_scale)};
  const int quality_limit = quality == core::EvaluationQuality::interactive ? 16 :
      quality == core::EvaluationQuality::preview ? 64 : 128;
  const int tap_radius = std::clamp(
      static_cast<int>(std::ceil(std::min(support, 1.0e6) * raster_scale)), 1, quality_limit);
  SkRuntimeEffectBuilder builder(runtime);
  builder.uniform("sourceCenter").set(center.data(), static_cast<int>(center.size()));
  builder.uniform("sourceHalfSize").set(half_size.data(), static_cast<int>(half_size.size()));
  builder.child("distanceField") = effect_parameter(effect, "radial_blur_distance", effect.radial_blur_distance, effect_bounds, raster_scale, raster_scale);
  builder.child("centerXField") = effect_parameter(effect, "radial_blur_center_x", effect.radial_blur_center_x, effect_bounds, raster_scale, raster_scale);
  builder.child("centerYField") = effect_parameter(effect, "radial_blur_center_y", effect.radial_blur_center_y, effect_bounds, raster_scale, raster_scale);
  builder.uniform("mode") = static_cast<int>(effect.radial_blur_mode);
  builder.uniform("sharp") = effect.radial_blur_sharp ? 1 : 0;
  builder.uniform("tapRadius") = tap_radius;
  builder.child("inputImage") = input_image->makeShader(
      SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  return builder.makeShader();
}
