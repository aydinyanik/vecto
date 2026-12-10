// Included after projected_blur_level. Sweep the input alpha rather than a
// contact-plane projection. Inverse rays are clipped to the source bounds, and
// quality-bounded sampling and a Gaussian pyramid stay on the active backend.
bool draw_silhouette_shadow(SkCanvas& target, const core::EvaluatedEffect& effect,
                            const sk_sp<SkImage>& input, core::Rect bounds, double scale,
                            core::EvaluationQuality quality, SceneDrawMetrics& metrics,
                            sk_sp<SkShader> variable_softness = {}, bool source_radiance = false) {
  const auto source = effect.projected_source_bounds;
  const bool light_rays=effect.type==core::EffectType::light_rays;
  auto layout = light_rays?core::light_ray_projection(effect,source):core::projected_shadow_layout(effect, source);
  if(light_rays) layout.length=field_support(effect,"projected_length",effect.projected_length);
  const float near_sigma = static_cast<float>(layout.sigma(0) * scale);
  const float far_sigma = static_cast<float>(layout.sigma(layout.length) * scale);
  // Perspective scales both the silhouette and its prefiltered penumbra.
  float maximum = std::max(near_sigma, far_sigma / static_cast<float>(layout.fan));
  if(light_rays) for(const auto& map:effect.parameter_maps) if(map.property=="blur_radius") maximum=std::max(maximum,float(map.support*scale)+far_sigma-near_sigma);
  static const auto runtime = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader b0; uniform shader b1; uniform shader b2;
    uniform shader b3; uniform shader b4; uniform shader b5;
    uniform shader b6; uniform shader b7; uniform shader b8;
    uniform float4 sourceBox;
    uniform float4 centerOffset;
    uniform float4 ray;
    uniform float4 softness;
    uniform float2 flips;
    uniform shader radius; uniform float pixelScale; uniform float penumbraSlope;
    uniform int rayMode; uniform int sourceRadiance; uniform float4 rayProjection;
    uniform shader sourceReach; uniform shader sourceRamp;
    uniform float4 sourceTint; uniform float maximumReach; uniform float sourceWidth; uniform float cone;
    uniform int colorMode; uniform int rampAlong;
    float4 rayEmission(float4 c,float2 emitter,float2 p,float distance) {
      float reach=max(sourceReach.eval(emitter).r*pixelScale,0);
      if(reach<=0 || distance>reach) return float4(0);
      float t=clamp(distance/reach,0,1);
      if(colorMode==1) c*=float4(sourceTint.rgb*sourceTint.a,sourceTint.a);
      else if(colorMode==2) c=float4(sourceTint.rgb*sourceTint.a,sourceTint.a)*c.a;
      else if(colorMode==3) {
        float2 d=p-rayProjection.xy;
        float across=dot(d,float2(rayProjection.w,-rayProjection.z));
        float coordinate=rayMode==1?atan(across,dot(d,rayProjection.zw))/max(cone,.001):across/max(sourceWidth,1);
        c=sourceRamp.eval(float2((rampAlong!=0?t:clamp(coordinate+.5,0,1))*1023+.5,.5))*c.a;
      }
      return c*(1-ray.w*t)*(1-smoothstep(.95,1,t));
    }
    float4 sampleImage(float i, float2 p) {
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
    float4 sampleLevel(float i,float2 p) {
      float4 c=sampleImage(i,p);return sourceRadiance!=0?c:float4(c.a);
    }
    float4 tangent(float4 a, float4 b) {
      return .5 * (sign(a) + sign(b)) * min(.5 * abs(a + b), 2.0 * min(abs(a), abs(b)));
    }
    float4 emissionAt(float2 p, float t, float baseSigma, float travel) {
      p = centerOffset.xy + (p - centerOffset.xy) * flips;
      if (softness.z <= 0.0) return sampleLevel(0,p);
      float sigma = rayMode!=0 ? baseSigma+t*travel*penumbraSlope : (softness.x + t * softness.y) / (1.0 + ray.z * t);
      float level = clamp(2.0 * log2(1.0 + sigma / softness.z), 0.0, 8.0);
      float i = min(floor(level), 7.0), f = level - i;
      float4 a = sampleLevel(i - 1.0, p), b = sampleLevel(i, p);
      float4 c = sampleLevel(i + 1.0, p), d = sampleLevel(i + 2.0, p);
      float4 m0 = tangent(b - a, c - b), m1 = tangent(c - b, d - c);
      float f2 = f * f, f3 = f2 * f;
      return (2*f3 - 3*f2 + 1)*b + (f3 - 2*f2 + f)*m0 +
             (-2*f3 + 3*f2)*c + (f3 - f2)*m1;
    }
    float2 clipAxis(float p, float delta, float low, float high) {
      if (abs(delta) < .00001) return p >= low && p <= high ? float2(0, 1) : float2(1, 0);
      float a = (low - p) / delta, b = (high - p) / delta;
      return float2(min(a, b), max(a, b));
    }
    half4 main(float2 p) {
      float2 start = p - centerOffset.zw;
      float fan = 1.0 + ray.z;
      float2 end = centerOffset.xy + (start - centerOffset.xy - ray.xy) / fan;
      if(rayMode!=0) {
        start=p;
        end=rayMode==1?rayProjection.xy:p-rayProjection.zw*max(dot(p-rayProjection.xy,rayProjection.zw),0);
        if(sourceRadiance!=0) {
          float2 direction=rayMode==1?(p-rayProjection.xy)/max(length(p-rayProjection.xy),.000001):rayProjection.zw;
          float travel=rayMode==1?min(length(p-rayProjection.xy),maximumReach):maximumReach;
          end=p-direction*travel;
        }
      }
      float2 delta = end - start;
      float2 x = clipAxis(start.x, delta.x, sourceBox.x, sourceBox.z);
      float2 y = clipAxis(start.y, delta.y, sourceBox.y, sourceBox.w);
      float low = max(0.0, max(x.x, y.x)), high = min(1.0, min(x.y, y.y));
      if (low > high) return half4(0);
      float steps = clamp(ceil(length(delta) * (high - low) / .75), 1.0, softness.w);
      float4 light = float4(0);
      for (int i = 0; i <= 512; ++i) {
        if (float(i) > steps) break;
        float u = mix(low, high, float(i) / steps);
        // Inverse perspective is linear in u, but travel/fade is linear in t.
        float t = u / (fan - ray.z * u);
        float attenuation = rayMode!=0?1.0:1.0 - ray.w * t;
        float2 emitter=start+delta*u;
        float4 candidate=emissionAt(emitter,t,radius.eval(p).r*pixelScale,length(delta));
        if(sourceRadiance!=0) candidate=rayEmission(candidate,emitter,p,length(delta)*u);
        light = max(light, candidate * attenuation);
        // Union, rather than alpha-over, preserves translucent source pixels.
        if (sourceRadiance==0 && light.a >= attenuation - .001) break;
      }
      return half4(light);
    }
  )")).effect;
  if (!runtime) return false;
  SkRuntimeShaderBuilder builder(runtime);
  const auto sharp = input->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
      SkSamplingOptions{SkFilterMode::kLinear});
  builder.child("b0") = sharp;
  constexpr std::array<const char*, 8> children{"b1", "b2", "b3", "b4", "b5", "b6", "b7", "b8"};
  const float first = maximum < .01F ? 0 : maximum / 15;
  float previous_sigma = 0, reduction = 1;
  auto previous = input;
  for (std::size_t i = 0; i < children.size(); ++i) {
    if (first == 0) { builder.child(children[i]) = sharp; continue; }
    const float sigma = first * (std::exp2(float(i + 1) * .5F) - 1);
    const float step = std::clamp(previous_sigma / (2 * reduction), 1.0F, std::sqrt(2.0F));
    auto blurred = projected_blur_level(target, previous,
        std::sqrt(sigma * sigma - previous_sigma * previous_sigma) / reduction, step, metrics);
    if (!blurred) return false;
    reduction *= step;
    builder.child(children[i]) = blurred->makeShader(SkTileMode::kDecal, SkTileMode::kDecal,
        SkSamplingOptions{SkFilterMode::kLinear}, SkMatrix::Scale(reduction, reduction));
    previous = std::move(blurred); previous_sigma = sigma;
  }
  const float left = static_cast<float>((source.x - bounds.x) * scale);
  const float top = static_cast<float>((source.y - bounds.y) * scale);
  const float width = static_cast<float>(source.width * scale), height = static_cast<float>(source.height * scale);
  const float pad = maximum * 3;
  builder.uniform("sourceBox") = SkV4{left - pad, top - pad, left + width + pad, top + height + pad};
   if(light_rays && !source_radiance) builder.uniform("sourceBox")=SkV4{0,0,float(input->width()),float(input->height())};
  builder.uniform("centerOffset") = SkV4{left + width * .5F, top + height * .5F,
      static_cast<float>(effect.shadow_offset.x * scale), static_cast<float>(effect.shadow_offset.y * scale)};
  builder.uniform("ray") = SkV4{static_cast<float>(layout.direction.x * layout.length * scale),
      static_cast<float>(layout.direction.y * layout.length * scale),
      static_cast<float>(layout.fan - 1), static_cast<float>(effect.projected_fade)};
  const float samples = quality == core::EvaluationQuality::interactive ? 96.0F :
      (quality == core::EvaluationQuality::final ? 512.0F : 256.0F);
  builder.uniform("softness") = SkV4{near_sigma, far_sigma - near_sigma, first, samples};
  builder.uniform("flips") = SkV2{effect.projected_flip_x ? -1.0F : 1.0F, effect.projected_flip_y ? -1.0F : 1.0F};
  builder.child("radius")=variable_softness?std::move(variable_softness):SkShaders::Color(SK_ColorBLACK);
  builder.uniform("pixelScale")=float(scale);builder.uniform("penumbraSlope")=float(layout.spread_slope/3);
  builder.uniform("rayMode")=light_rays?(effect.projected_perspective?1:2):0;
  builder.uniform("sourceRadiance")=int(source_radiance);
  builder.uniform("rayProjection")=SkV4{float((layout.origin.x-bounds.x)*scale),float((layout.origin.y-bounds.y)*scale),float(layout.direction.x),float(layout.direction.y)};
  builder.child("sourceReach")=source_radiance?effect_parameter(effect,"projected_length",effect.projected_length,bounds,scale):SkShaders::Color(SK_ColorBLACK);
  builder.child("sourceRamp")=source_radiance && effect.light_color_mode==core::LightColorMode::ramp?light_ramp_shader(effect.noise_texture.stops,effect.ramp_interpolation,effect.ramp_longest_hue_route):SkShaders::Color(SK_ColorWHITE);
  builder.uniform("sourceTint")=working_color(effect.shadow_color);
  builder.uniform("maximumReach")=float(layout.length*scale);builder.uniform("sourceWidth")=width;
  builder.uniform("cone")=float(effect.rays_cone*std::numbers::pi/180);
  builder.uniform("colorMode")=int(effect.light_color_mode);builder.uniform("rampAlong")=int(effect.rays_ramp_along);
  auto shader = builder.makeShader();
  if (!shader) return false;
  SkPaint paint; paint.setShader(std::move(shader));
  auto color = effect.shadow_color; color.alpha *= effect.shadow_opacity;
  if(!light_rays) paint.setColorFilter(SkColorFilters::Blend(sk_color(color), nullptr, SkBlendMode::kSrcIn));
  target.drawPaint(paint);
  ++metrics.draw_calls;
  return true;
}
