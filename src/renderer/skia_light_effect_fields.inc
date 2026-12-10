// Field-driven light effects retain the existing alpha-mask -> spread -> blur
// -> tint pipeline. Only the spatial sampling changes; the shared light stage
// still owns blend order, Effect Only, and independent FX opacity.
bool draw_spatial_light_effect(SkSurface& output, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, double scale,
    core::EvaluationQuality quality, SceneDrawMetrics& metrics) {
  const bool inner = effect.type == core::EffectType::inner_shadow || effect.type == core::EffectType::inner_glow;
  const bool shadow = effect.type == core::EffectType::drop_shadow || effect.type == core::EffectType::inner_shadow;
  const int taps = quality == core::EvaluationQuality::interactive ? 8 : quality == core::EvaluationQuality::preview ? 12 : 16;
  const auto image_shader = [](const sk_sp<SkImage>& image) {
    return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kLinear));
  };
  sk_sp<SkImage> mask = input;
  if (field_support(effect, "spread_radius", effect.spread_radius) > 0) {
    const auto radius = effect_parameter(effect, "spread_radius", effect.spread_radius, bounds, scale, scale);
    mask = spread_light_alpha(output, input, radius, inner, metrics);
    if (!mask) return false;
  }
  static const auto runtime = effect_field_runtime((field_blur_sampling_source() + R"(
    uniform shader original; uniform shader radius; uniform shader offsetX; uniform shader offsetY;
    uniform int inner; uniform int taps; uniform float4 offsetBasis;
    half4 main(float2 p) {
      float2 offset=offsetBasis.xy*offsetX.eval(p).r+offsetBasis.zw*offsetY.eval(p).r;
      half alpha=variable_gaussian(p-offset,max(radius.eval(p).r,0),taps).a;
      if(inner!=0) alpha=original.eval(p).a*(1-alpha);
      return half4(0,0,0,alpha);
    }
  )").c_str());
  const auto radius = effect_parameter(effect,"blur_radius",effect.blur_radius,bounds,scale,scale);
  const auto x = effect_parameter(effect,shadow ? "shadow_x" : "",shadow ? effect.shadow_offset.x : 0,bounds,scale,scale);
  const auto y = effect_parameter(effect,shadow ? "shadow_y" : "",shadow ? effect.shadow_offset.y : 0,bounds,scale,scale);
  if (!runtime || !radius || !x || !y || !mask) { ++metrics.effect_surface_failures; return false; }
  const auto pyramid = field_blur_pyramid(output,mask,field_support(effect,"blur_radius",effect.blur_radius)*scale,taps,metrics);
  if (!pyramid) { ++metrics.effect_surface_failures; return false; }
  SkRuntimeEffectBuilder builder(runtime);
  pyramid->bind(builder); builder.child("original")=image_shader(input);
  builder.child("radius")=radius; builder.child("offsetX")=x; builder.child("offsetY")=y;
  builder.uniform("inner")=inner ? 1 : 0; builder.uniform("taps")=taps;
  const auto& basis=effect.shadow_offset_basis; builder.uniform("offsetBasis")=SkV4{float(basis.a),float(basis.b),float(basis.c),float(basis.d)};
  SkPaint paint; paint.setShader(builder.makeShader());
  if (!paint.getShader()) { ++metrics.effect_surface_failures; return false; }
  auto color = effect.shadow_color; color.alpha *= effect.shadow_opacity; paint.setColorFilter(SkColorFilters::Blend(sk_color(color),nullptr,SkBlendMode::kSrcIn));
  output.getCanvas()->drawRect(SkRect::MakeWH(float(input->width()),float(input->height())),paint);
  return true;
}
