#include "skia_lens_detail.inc"

sk_sp<SkRuntimeEffect> lens_blur_runtime(int taps) {
  struct Programs { std::array<sk_sp<SkRuntimeEffect>, 4> programs; };
  auto& programs = render_caches().get<Programs>().programs;
  const auto slot = taps == 8 ? 0 : taps == 16 ? 1 : taps == 32 ? 2 : 3;
  if (programs[slot]) return programs[slot];
  std::string source = field_blur_sampling_source() + R"(
    uniform shader radiusMap;
    uniform shader aperture;
    uniform shader apertureMean;
    uniform float2 rotation;
    uniform float aspect;
    uniform float outputScale;
    half4 main(float2 pixel) {
      float2 p = pixel * outputScale;
      float radius = max(0.0, radiusMap.eval(p).r);
      float4 original = float4(image.eval(p));
      if (radius < .001) return half4(original);
      float3 mean = float3(apertureMean.eval(float2(.5)).rgb);
      float3 total = float3(0), coverage = float3(0);
  )";
  const auto n = std::to_string(taps);
  source += "float lod = min(log2(max(1.0, 2.0*radius*max(1.0,aspect)/" + n + ".0)),float(blurLastLevel));\n";
  source += "int level=int(floor(lod)); float fraction=fract(lod);\n";
  source += "for(int y=0;y<" + n + ";++y) for(int x=0;x<" + n + ";++x) {\n";
  source += "float2 cell=float2(x,y)+.5; float3 w=float3(aperture.eval(cell).rgb)/(max(mean,float3(1e-12))*" + std::to_string(taps*taps) + ".0);\n";
  source += "if(max(w.r,max(w.g,w.b))>0.0) { float2 v=(cell/" + n + ".0*2.0-1.0)*radius; v.x*=aspect;\n";
  source += R"(
        float2 offset=float2(rotation.x*v.x-rotation.y*v.y, rotation.y*v.x+rotation.x*v.y);
        // Subtract: a point highlight produces the aperture, not its reflection.
        float4 value=float4(blur_level(p-offset,level));
        if(fraction>0.0) value=mix(value,float4(blur_level(p-offset,level+1)),fraction);
        total+=value.rgb*w; coverage+=value.a*w;
      }}
      // Each color channel conserves energy independently. Missing channels
      // use the sharp input; a completely black aperture is a stable bypass.
      total=float3(mean.r>1e-12?total.r:original.r, mean.g>1e-12?total.g:original.g, mean.b>1e-12?total.b:original.b);
      coverage=float3(mean.r>1e-12?coverage.r:original.a, mean.g>1e-12?coverage.g:original.a, mean.b>1e-12?coverage.b:original.a);
      float alpha=clamp(max(coverage.r,max(coverage.g,coverage.b)),0.0,1.0);
      return half4(alpha>0.0?total:float3(0),alpha);
    }
  )";
  programs[slot] = effect_field_runtime(source.c_str());
  return programs[slot];
}

// `wired_aperture` is an aperture image wired in an FX Graph (null keeps the artwork or disc).
bool draw_lens_blur_stage(SkSurface& output, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double scale,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics, const sk_sp<SkImage>& wired_aperture = {}) {
  const double maximum = field_support(effect, "blur_radius", effect.blur_radius) * scale;
  if (maximum <= 0) {
    output.getCanvas()->drawImage(input, 0, 0); ++metrics.draw_calls; return true;
  }
  const int budget = quality == core::EvaluationQuality::interactive ? 16 :
      quality == core::EvaluationQuality::preview ? 32 : 64;
  int taps = 8;
  while (taps < budget && taps < 2 * maximum * std::max(1., effect.lens.aspect)) taps *= 2;
  const auto runtime = lens_blur_runtime(taps);
  const auto kernel = lens_aperture(output, effect, taps, quality, metrics, wired_aperture);
  const auto pyramid = field_blur_pyramid(output, input, maximum * std::max(1., effect.lens.aspect), taps, metrics, true);
  if (!runtime || !kernel || !pyramid) return false;
  const auto radius = effect_parameter(effect, "blur_radius", effect.blur_radius, bounds, scale, scale);
  if (!radius) return false;
  // Limit reconstruction to a fraction of an aperture cell: small highlights
  // still contain the aperture's hard edges, even at a large blur radius.
  int divisor = 1;
  if (effect.parameter_maps.empty())
    while (divisor < 64 && maximum * std::min(1., effect.lens.aspect) / (divisor * 2) >= taps) divisor *= 2;
  sk_sp<SkSurface> reduced;
  auto* target = &output;
  if (divisor > 1 || effect.lens.sharpness > 0) {
    reduced = output.makeSurface(working_surface_info((output.width()+divisor-1)/divisor, (output.height()+divisor-1)/divisor));
    if (!reduced) return false;
    ++metrics.effect_surface_allocations; target = reduced.get();
  }
  SkRuntimeEffectBuilder builder(runtime); pyramid->bind(builder);
  builder.child("radiusMap") = radius;
  builder.child("aperture") = kernel->weights->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  builder.child("apertureMean") = kernel->mean->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, SkSamplingOptions{});
  const auto radians = effect.lens.rotation * 3.14159265358979323846 / 180.;
  builder.uniform("rotation") = SkV2{float(std::cos(radians)), float(std::sin(radians))};
  builder.uniform("aspect") = float(effect.lens.aspect);
  builder.uniform("outputScale") = float(divisor);
  SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(builder.makeShader());
  if (!paint.getShader()) return false;
  target->getCanvas()->drawPaint(paint); ++metrics.draw_calls;
  if (reduced) {
    auto image = reduced->makeImageSnapshot(); if (!image) return false;
    if (effect.lens.sharpness > 0) {
      SkMatrix matrix; matrix.setScale(float(divisor),float(divisor));
      auto sampled = image->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,
          SkSamplingOptions(SkFilterMode::kLinear),&matrix);
      SkPaint detail; detail.setBlendMode(SkBlendMode::kSrc);
      auto mean = kernel->mean->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions{});
      detail.setShader(lens_detail_shader(sampled,radius,mean,effect.lens.sharpness,
          2*std::max(1.,effect.lens.aspect)/taps));
      if (!detail.getShader()) return false;
      output.getCanvas()->drawPaint(detail); ++metrics.draw_calls;
      return true;
    }
    SkAutoCanvasRestore restore(output.getCanvas(), true);
    output.getCanvas()->scale(float(divisor), float(divisor));
    SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
    output.getCanvas()->drawImage(image, 0, 0, SkSamplingOptions(SkFilterMode::kLinear), &copy);
    ++metrics.draw_calls;
  }
  return true;
}
