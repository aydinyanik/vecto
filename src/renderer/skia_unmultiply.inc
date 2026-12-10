// Recover the least coverage whose foreground fits the linear RGB unit cube.
// Working input/output is premultiplied F16; there are no readbacks or neighbors.
sk_sp<SkShader> unmultiply_shader(const core::EvaluatedEffect& effect, const sk_sp<SkImage>& input) {
  static const auto runtime = effect_field_runtime((std::string(kLightAlphaSksl) + R"(
    uniform shader image;
    uniform float3 background;
    float coverage(float color, float bg) {
      if (color == bg) return 0;
      // An extended-range channel cannot be explained by a bounded foreground:
      // retain its input coverage and RGB rather than clip away HDR/negative data.
      if (color < 0 || color > 1) return 1;
      if (color > bg) return (color-bg)/(1-bg);
      return (bg-color)/bg;
    }
    half4 main(float2 p) {
      float4 source = float4(image.eval(p));
      // Zero-alpha light is weighted like coverage, so it becomes coverage here.
      float w = lightWeight(source);
      if (w <= 0) return half4(source);
      float3 color = source.rgb/w;
      float amount = clamp(max(coverage(color.r,background.r),
          max(coverage(color.g,background.g),coverage(color.b,background.b))),0,1);
      if (amount <= 0) return half4(0);
      // F=(C-(1-amount)*B)/amount, A'=A*amount. Cancel the division
      // analytically when premultiplying, avoiding unstable near-zero RGB.
      float3 premul = source.rgb-w*(1-amount)*background;
      return half4(clamp(premul,-65504,65504),w*amount);
    }
  )").c_str());
  if (!runtime || !input) return nullptr;
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = input->makeShader(SkSamplingOptions{});
  const auto color = working_color(effect.unmultiply_color);
  builder.uniform("background") = SkV3{std::clamp(color.fR,0.f,1.f),
      std::clamp(color.fG,0.f,1.f),std::clamp(color.fB,0.f,1.f)};
  return builder.makeShader();
}
