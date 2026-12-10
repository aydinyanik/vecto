double cubic(double a, double b, double c, double d, double t) noexcept {
  const double u = 1.0 - t;
  return u * u * u * a + 3.0 * u * u * t * b +
      3.0 * u * t * t * c + t * t * t * d;
}

double sample_curve(const std::vector<core::SplineProfilePoint>& curve,
                    double x) noexcept {
  if (curve.size() < 2) return std::clamp(x, 0.0, 1.0);
  x = std::clamp(x, 0.0, 1.0);
  auto right = std::ranges::upper_bound(curve, x, {},
                                        &core::SplineProfilePoint::position);
  if (right == curve.begin()) return std::clamp(right->value, 0.0, 1.0);
  if (right == curve.end()) return std::clamp(curve.back().value, 0.0, 1.0);
  const auto& p1 = *(right - 1);
  const auto& p2 = *right;
  // Preserve exact knots before inversion: a tiny error can be amplified by Master.
  if (x == p1.position) return std::clamp(p1.value, 0.0, 1.0);
  const double x1 = p1.position, x2 = p2.position;
  const double cx1 = x1 + p1.out_handle.x;
  const double cx2 = x2 + p2.in_handle.x;
  double low = 0.0, high = 1.0;
  for (int iteration = 0; iteration < 18; ++iteration) {
    const double middle = (low + high) * 0.5;
    if (cubic(x1, cx1, cx2, x2, middle) < x) low = middle;
    else high = middle;
  }
  const double t = (low + high) * 0.5;
  return std::clamp(cubic(p1.value, p1.value + p1.out_handle.y,
                          p2.value + p2.in_handle.y, p2.value, t), 0.0, 1.0);
}

double apply_levels(double input, const core::EffectLevelsChannel& channel) noexcept {
  const double normalized = std::clamp(
      (input - channel.input_black) /
          std::max(1.0e-9, channel.input_white - channel.input_black),
      0.0, 1.0);
  const double corrected = std::pow(normalized, 1.0 / channel.gamma);
  return std::clamp(channel.output_black +
      corrected * (channel.output_white - channel.output_black), 0.0, 1.0);
}

#include "skia_color_adjustment_math.inc"
sk_sp<SkRuntimeEffect> float_adjustment_effect() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForColorFilter(SkString((std::string(kLightAlphaSksl) + kColorAdjustmentMath + R"(
    uniform shader table;
    uniform float encoded;
    uniform float analyticBCG;
    uniform float analyticHSL;
    uniform float3 hsl;
    uniform float colorize;
    uniform float3 bcg;
    half4 main(half4 pixel) {
      float w=lightWeight(float4(pixel));
      if (w<=0 && (analyticHSL>.5 || analyticBCG>.5)) return pixel;
      // Zero-alpha light keeps its weight unless the Alpha transfer assigns more coverage.
      float a=pixel.a, light=a>0 ? 0.0 : w;
      float3 c=w>0 ? float3(pixel.rgb)/w : float3(0);
      // HSLA is a deliberately bounded encoded-sRGB adjustment. Its bounds are
      // explicit here, independent of Skia's CPU/GPU matrix-filter differences.
      if (analyticHSL>.5) c=clamp(c,0.0,1.0);
      if (encoded>.5) c=float3(encode(c.r),encode(c.g),encode(c.b));
      if (analyticHSL>.5) {
        c=adjust_hsl(c,hsl,colorize);
      } else if (analyticBCG>.5) {
        c=adjust_bcg(c,bcg);
      } else {
        float3 t=clamp(c,0.0,1.0)*1023+.5;
        c=float3(table.eval(float2(t.r,.5)).r,
                 table.eval(float2(t.g,.5)).g,
                 table.eval(float2(t.b,.5)).b);
        a=table.eval(float2(clamp(a,0.0,1.0)*1023+.5,.5)).a;
      }
      if (encoded>.5) c=float3(decode(c.r),decode(c.g),decode(c.b));
      return half4(c*max(a,light),a);
    })").c_str()));
    if (!result.effect) throw std::runtime_error(result.errorText.c_str());
    return result.effect;
  }();
  return effect;
}

bool same_curve_geometry(const std::vector<core::SplineProfilePoint>& a,
                         const std::vector<core::SplineProfilePoint>& b) noexcept {
  return std::ranges::equal(a, b, [](const auto& p, const auto& q) {
    return p.position == q.position && p.value == q.value && p.in_handle == q.in_handle &&
        p.out_handle == q.out_handle;
  });
}

// The Levels/Curves transfer table, kept for repeated parameters: building it costs
// thousands of pow/Bezier inversions, and a kept image also keeps its GPU upload.
sk_sp<SkShader> adjustment_table(const core::EvaluatedEffect& effect) {
  struct Entry {
    core::EffectType type{};
    bool full{};
    core::EffectLevelsSettings levels;
    core::EffectCurvesSettings curves;
    sk_sp<SkShader> shader;
  };
  struct Cache { std::array<Entry, 8> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>();
  const bool full = full_precision_active();
  const bool levels = effect.type == core::EffectType::levels;
  for (const auto& entry : cache.entries)
    if (entry.shader && entry.type == effect.type && entry.full == full &&
        (levels ? entry.levels == effect.levels
                : std::ranges::equal(entry.curves.channels, effect.curves.channels, same_curve_geometry)))
      return entry.shader;
  std::array<std::array<float, 1024>, 4> tables{};
  for (std::size_t channel = 0; channel < tables.size(); ++channel) {
    for (std::size_t index = 0; index < 1024; ++index) {
      const double input = static_cast<double>(index) / 1023.0;
      double output = input;
      if (effect.type == core::EffectType::levels) {
        output = apply_levels(input, effect.levels.channels[channel + 1]);
        if (channel < 3) output = apply_levels(output, effect.levels.channels[0]);
      } else if (effect.type == core::EffectType::curves) {
        output = sample_curve(effect.curves.channels[channel + 1], input);
        if (channel < 3) output = sample_curve(effect.curves.channels[0], output);
      }
      tables[channel][index] = static_cast<float>(output);
    }
  }
  // Runtime color filters use ES2 and require constant uniform-array indices.
  // Raw table components are independent data. Mark them premultiplied so the
  // working-image conversion does not multiply RGB transfers by the Alpha table.
  std::array<SkColor4f, 1024> pixels;
  for (std::size_t i = 0; i < pixels.size(); ++i)
    pixels[i] = {tables[0][i], tables[1][i], tables[2][i], tables[3][i]};
  const auto info = SkImageInfo::Make(1024, 1, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  auto table = precise_raster_image(SkPixmap(info, pixels.data(), sizeof(pixels)));
  if (!table) throw std::runtime_error("Floating adjustment table allocation failed");
  auto shader = table->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
      SkSamplingOptions(SkFilterMode::kLinear), nullptr);
  cache.entries[cache.next] = {effect.type, full, effect.levels, effect.curves, shader};
  cache.next = (cache.next + 1) % cache.entries.size();
  return shader;
}

sk_sp<SkColorFilter> adjustment_filter(const core::EvaluatedEffect& effect) {
  SkRuntimeColorFilterBuilder builder(float_adjustment_effect());
  builder.child("table") = effect.type == core::EffectType::levels || effect.type == core::EffectType::curves
      ? adjustment_table(effect) : SkShaders::Color(SK_ColorBLACK);
  builder.uniform("encoded") = effect.type == core::EffectType::brightness_contrast_gamma &&
      effect.linear_light ? 0.0F : 1.0F;
  builder.uniform("analyticHSL") = effect.type == core::EffectType::hue_saturation_luminance ? 1.0F : 0.0F;
  builder.uniform("colorize") = effect.colorize ? 1.0F : 0.0F;
  const float hsl[] = {static_cast<float>((effect.colorize ? effect.colorize_hue : effect.hue_shift)/360.0),
      static_cast<float>(effect.colorize ? effect.colorize_saturation : effect.saturation),
      static_cast<float>(effect.luminance)};
  builder.uniform("hsl").set(hsl,3);
  builder.uniform("analyticBCG") = effect.type == core::EffectType::brightness_contrast_gamma ? 1.0F : 0.0F;
  const float bcg[] = {static_cast<float>(effect.brightness),
      static_cast<float>(effect.contrast >= 0.0
          ? 1.0 / std::max(.001, 1.0 - effect.contrast) : 1.0 + effect.contrast),
      static_cast<float>(1.0 / effect.gamma)};
  builder.uniform("bcg").set(bcg, 3);
  auto adjusted = builder.makeColorFilter();
  return effect.adjustment_mix >= 1 ? adjusted : SkColorFilters::Lerp(
      static_cast<float>(effect.adjustment_mix), nullptr, adjusted);
}

