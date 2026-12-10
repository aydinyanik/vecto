sk_sp<SkRuntimeEffect> blend_paint_effect(core::BlendColorSpace space, bool longest_hue_route) {
  static std::array<sk_sp<SkRuntimeEffect>, 12> effects;
  static std::array<std::once_flag, 12> initialized;
  const auto index = static_cast<std::size_t>(space) * 2 + (longest_hue_route ? 1U : 0U);
  if (index >= effects.size()) return {};
  std::call_once(initialized[index], [&] {
    const auto source = blend_color_sksl(space, longest_hue_route) + R"(
      uniform shader sourceA;
      uniform shader sourceB;
      uniform float amount;
      half4 main(float2 p) {
        return half4(blendColors(float4(sourceA.eval(p)),float4(sourceB.eval(p)),amount));
      })";
    effects[index] = SkRuntimeEffect::MakeForShader(SkString(source.c_str())).effect;
  });
  return effects[index];
}
