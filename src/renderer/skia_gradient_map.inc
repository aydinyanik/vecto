// Six bounded, specialized Blend color-space programs; the existing FX ramp LUT
// and spatial parameter shaders are shared with other effects. No readbacks.
sk_sp<SkShader> gradient_map_shader(const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input) {
  static std::array<sk_sp<SkRuntimeEffect>, 6> programs;
  static std::array<std::once_flag, 6> initialized;
  const auto& settings = effect.gradient_map;
  const auto index = static_cast<std::size_t>(settings.color_space);
  if (!input || index >= programs.size()) return nullptr;
  std::call_once(initialized[index], [&] {
    programs[index] = effect_field_runtime((std::string(kLightAlphaSksl) + kColorAdjustmentMath +
        blend_color_sksl(settings.color_space) + R"(
      uniform shader image; uniform shader ramp; uniform shader strength; uniform shader position;
      uniform int source;
      float coordinate(float4 original, float2 p) {
        if (source == 10) return position.eval(p).r;
        float3 rgb = lightStraight(original);
        if (source == 0) return dot(rgb, float3(.2126,.7152,.0722));
        if (source == 6) return rgb.r;
        if (source == 7) return rgb.g;
        if (source == 8) return rgb.b;
        if (source == 9) return original.a;
        float3 bounded = clamp(rgb,0,1);
        float3 encoded = float3(encode(bounded.r),encode(bounded.g),encode(bounded.b));
        float value = max(encoded.r,max(encoded.g,encoded.b));
        if (source == 1) return value;
        if (source == 4) return value > 0 ? (value-min(encoded.r,min(encoded.g,encoded.b)))/value : 0;
        float3 hsl = extract_hsl(encoded);
        if (source == 2) return hsl.z;
        return source == 3 ? hsl.x : hsl.y;
      }
      half4 main(float2 p) {
        float4 original = float4(image.eval(p));
        float amount = clamp(strength.eval(p).r,0,1);
        float w = lightWeight(original);
        if (w <= 0 || amount <= 0) return half4(original);
        float t = clamp(coordinate(original,p),0,1);
        // The ramp is premultiplied linear RGB. Retain source coverage and let
        // authored stop alpha attenuate it; transparent padding never fills.
        // Zero-alpha light blends at its weight and keeps alpha 0.
        float4 mapped = float4(ramp.eval(float2(.5+t*1023,.5)))*w;
        float4 result = blendColors(float4(original.rgb,w),mapped,amount);
        return half4(clamp(result.rgb,-65504,65504),original.a > 0 ? result.a : original.a);
      }
    )").c_str());
  });
  if (!programs[index]) return nullptr;
  auto ramp = light_ramp_shader(effect.noise_texture.stops, effect.ramp_interpolation, effect.ramp_longest_hue_route);
  auto strength = effect_parameter(effect, "gradient_map.strength", settings.strength, bounds, scale);
  auto position = effect_parameter(effect, "gradient_map.position", settings.position, bounds, scale);
  if (!ramp || !strength || !position) return nullptr;
  SkRuntimeEffectBuilder builder(programs[index]);
  builder.child("image") = input->makeShader(SkSamplingOptions{});
  builder.child("ramp") = std::move(ramp);
  builder.child("strength") = std::move(strength);
  builder.child("position") = std::move(position);
  builder.uniform("source") = int(settings.source);
  return builder.makeShader();
}
