// Light energy is unbounded in the linear F16 working buffer. Native Plus has
// saturating semantics; keep only coverage bounded for these emitting effects.
void apply_light_blend(SkPaint& paint,const core::EvaluatedEffect& effect) {
  if ((!core::is_radiance_effect(effect.type) && effect.type!=core::EffectType::lens_flare) ||
      effect.blend_mode!=core::BlendMode::add) {
    apply_blend_mode(paint,effect.blend_mode);return;
  }
  static const auto runtime=SkRuntimeEffect::MakeForBlender(SkString(R"(
    half4 main(half4 source,half4 destination) {
      return half4(source.rgb+destination.rgb,min(source.a+destination.a,1));
    }
  )")).effect;
  if (!runtime) throw std::runtime_error("Light energy compositor unavailable");
  paint.setBlender(SkRuntimeEffectBuilder(runtime).makeBlender());
}
