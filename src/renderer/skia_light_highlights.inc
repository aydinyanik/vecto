// Extract highlights in the premultiplied linear working space. Threshold is
// measured in straight luminance, while emission retains source coverage/HDR.
sk_sp<SkImage> light_highlights(SkSurface& target,const sk_sp<SkImage>& input,
    const core::EvaluatedEffect& effect,SceneDrawMetrics& metrics) {
  static const auto runtime=effect_field_runtime((std::string(kLightAlphaSksl)+R"(
    uniform shader image; uniform float threshold; uniform float knee;
    float4 main(float2 p) {
      float4 c=image.eval(p);float w=lightWeight(c,.000001);if(w<=0) return float4(0);
      float luminance=max(dot(c.rgb/w,float3(.2126,.7152,.0722)),0);
      float width=threshold*knee;
      float soft=clamp(luminance-threshold+width,0,2*width);
      soft=soft*soft/max(4*width,.000001);
      float weight=max(luminance-threshold,soft)/max(luminance,.000001);
      return float4(c.rgb*weight,c.a*clamp(weight,0,1));
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  auto surface=target.makeSurface(working_surface_info(input->width(),input->height()));
  if (!surface) return nullptr;
  ++metrics.effect_surface_allocations;
  metrics.largest_effect_surface_bytes=std::max(metrics.largest_effect_surface_bytes,
      std::size_t(input->width())*std::size_t(input->height())*working_surface_bytes_per_pixel());
  SkRuntimeShaderBuilder builder(runtime);
  builder.child("image")=input->makeShader(SkSamplingOptions(SkFilterMode::kLinear));
  builder.uniform("threshold")=float(effect.light_threshold);
  builder.uniform("knee")=float(effect.light_knee);
  SkPaint paint;paint.setBlendMode(SkBlendMode::kSrc);paint.setShader(builder.makeShader());
  surface->getCanvas()->drawPaint(paint);++metrics.draw_calls;
  return surface->makeImageSnapshot();
}

const char* highlight_color_source() {
  return R"(
    uniform float4 tint; uniform int colorMode; uniform float saturation;
    float4 color_light(float4 c,float amount) {
      float luminance=max(dot(c.rgb,float3(.2126,.7152,.0722)),0);
      float3 rgb=max(mix(float3(luminance),c.rgb,saturation),float3(0));
      if(colorMode==1) {rgb*=tint.rgb*tint.a;c.a*=tint.a;}
      if(colorMode==2) {rgb=tint.rgb*luminance*tint.a;c.a*=tint.a;}
      return float4(rgb*amount,c.a*min(amount,1));
    }
  )";
}

void bind_highlight_color(SkRuntimeShaderBuilder& builder,const core::EvaluatedEffect& effect) {
  builder.uniform("tint")=working_color(effect.shadow_color);
  builder.uniform("colorMode")=int(effect.light_color_mode);
  builder.uniform("saturation")=float(effect.light_saturation);
}
