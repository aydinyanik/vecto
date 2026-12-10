// Included by skia_effect_draw.cpp. Projection and the penumbra stay on the
// current Skia backend. Prefiltered, progressively reduced Gaussian levels avoid
// aliasing the silhouette. Smooth interpolation avoids visible level boundaries.
#include "skia_silhouette_shadow.inc"

bool draw_projected_shadow(SkCanvas& target, const core::EvaluatedEffect& effect,
                           const sk_sp<SkImage>& input, core::Rect bounds,
                           double scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  const auto source = effect.projected_source_bounds;
  if (source.empty() || effect.projected_length <= 0 || effect.shadow_opacity <= 0) return true;
  if (effect.projected_silhouette)
    return draw_silhouette_shadow(target, effect, input, bounds, scale, quality, metrics);
  const auto layout = core::projected_shadow_layout(effect, source);
  const auto source_quad = core::projected_shadow_source_quad(effect, source);
  const auto quad = layout.quad();
  const auto pixel = [&](core::Point p) {
    return SkPoint::Make(static_cast<float>((p.x - bounds.x) * scale),
                         static_cast<float>((p.y - bounds.y) * scale));
  };
  SkPoint from[4], to[4];
  for (std::size_t i = 0; i < 4; ++i) { from[i] = pixel(source_quad[i]); to[i] = pixel(quad[i]); }
  SkMatrix projection;
  if (!projection.setPolyToPoly(from, to)) return false;
  auto sharp_surface = target.makeSurface(working_surface_info(input->width(), input->height()));
  if (!sharp_surface) { ++metrics.effect_surface_failures; return false; }
  ++metrics.effect_surface_allocations;
  sharp_surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  SkPaint mask;
  mask.setAntiAlias(artwork_antialias());
  auto silhouette = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions{SkFilterMode::kLinear}, projection);
  if (effect.projected_fade > 0) {
    // Fade the projected alpha before softness, so the penumbra stays smooth.
    // Distance follows the projection axis, independently of skew and input flips.
    const SkPoint axis[]{pixel(layout.origin), pixel({
        layout.origin.x + layout.direction.x * layout.length,
        layout.origin.y + layout.direction.y * layout.length})};
    const SkColor4f colors[]{{1, 1, 1, 1},
        {1, 1, 1, 1 - static_cast<float>(effect.projected_fade)}};
    silhouette = SkShaders::Blend(SkBlendMode::kDstIn, std::move(silhouette),
        SkShaders::LinearGradient(axis, {{colors, SkTileMode::kClamp}, {}}));
  }
  mask.setShader(std::move(silhouette));
  auto color = effect.shadow_color;
  color.alpha *= effect.shadow_opacity;
  mask.setColorFilter(SkColorFilters::Blend(sk_color(color), nullptr, SkBlendMode::kSrcIn));
  SkPathBuilder polygon;
  polygon.moveTo(to[0]);
  for (int i = 1; i < 4; ++i) polygon.lineTo(to[i]);
  polygon.close();
  sharp_surface->getCanvas()->drawPath(polygon.detach(), mask);
  ++metrics.draw_calls;
  const auto sharp = sharp_surface->makeImageSnapshot();
  const float maximum = static_cast<float>(layout.sigma(layout.length) * scale);
  if (maximum < .01F) { target.drawImage(sharp, 0, 0); return true; }
  if (layout.spread_slope == 0) {
    const auto blurred = projected_blur_level(target, sharp, maximum, 1, metrics);
    if (!blurred) return false;
    target.drawImage(blurred, 0, 0);
    return true;
  }
  static const auto runtime = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader b0; uniform shader b1; uniform shader b2;
    uniform shader b3; uniform shader b4; uniform shader b5;
    uniform shader b6; uniform shader b7; uniform shader b8;
    uniform float4 axis;
    uniform float4 softness;
    float4 sampleLevel(float i, float2 p) {
      if (i <= 0.0) return b0.eval(p);
      if (i < 2.0) return b1.eval(p);
      if (i < 3.0) return b2.eval(p);
      if (i < 4.0) return b3.eval(p);
      if (i < 5.0) return b4.eval(p);
      if (i < 6.0) return b5.eval(p);
      if (i < 7.0) return b6.eval(p);
      if (i < 8.0) return b7.eval(p);
      return b8.eval(p);
    }
    float4 tangent(float4 a, float4 b) {
      return .5 * (sign(a) + sign(b)) * min(.5 * abs(a + b), 2.0 * min(abs(a), abs(b)));
    }
    half4 main(float2 p) {
      float distance = clamp(dot(p - axis.xy, axis.zw), 0.0, softness.z);
      float sigma = softness.x + distance * softness.y;
      float level = clamp(2.0 * log2(1.0 + sigma / softness.w), 0.0, 8.0);
      float index = min(floor(level), 7.0), t = level - index;
      float4 a = sampleLevel(index - 1.0, p), b = sampleLevel(index, p);
      float4 c = sampleLevel(index + 1.0, p), d = sampleLevel(index + 2.0, p);
      float4 m0 = tangent(b - a, c - b), m1 = tangent(c - b, d - c);
      // Monotone cubic interpolation: shared tangents at each level, no alpha
      // overshoot or sharp changes of gradient across the penumbra.
      float t2 = t * t, t3 = t2 * t;
      return half4((2*t3 - 3*t2 + 1)*b + (t3 - 2*t2 + t)*m0 +
                   (-2*t3 + 3*t2)*c + (t3 - t2)*m1);
    }
  )")).effect;
  if (!runtime) return false;
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("b0") = sharp->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions{SkFilterMode::kLinear});
  constexpr std::array<const char*, 8> children{"b1", "b2", "b3", "b4", "b5", "b6", "b7", "b8"};
  const float first = maximum / 15;
  float previous_sigma = 0, reduction = 1;
  auto previous = sharp;
  for (std::size_t i = 0; i < children.size(); ++i) {
    const float sigma = first * (std::exp2(float(i + 1) * .5F) - 1);
    // Reduce only an already low-pass-filtered image; directly shrinking the
    // sharp silhouette produced horizontal alias bands at pointed contacts.
    const float step = std::clamp(previous_sigma / (2 * reduction), 1.0F, std::sqrt(2.0F));
    auto blurred = projected_blur_level(target, previous,
        std::sqrt(sigma * sigma - previous_sigma * previous_sigma) / reduction, step, metrics);
    if (!blurred) return false;
    reduction *= step;
    builder.child(children[i]) = blurred->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions{SkFilterMode::kLinear}, SkMatrix::Scale(reduction, reduction));
    previous = std::move(blurred); previous_sigma = sigma;
  }
  const auto origin = pixel(layout.origin);
  builder.uniform("axis") = SkV4{origin.x(), origin.y(),
      static_cast<float>(layout.direction.x), static_cast<float>(layout.direction.y)};
  builder.uniform("softness") = SkV4{static_cast<float>(layout.sigma(0) * scale),
      static_cast<float>(layout.spread_slope / 3), static_cast<float>(layout.length * scale), first};
  auto shader = builder.makeShader();
  if (!shader) return false;
  SkPaint paint; paint.setShader(std::move(shader)); target.drawPaint(paint);
  return true;
}
