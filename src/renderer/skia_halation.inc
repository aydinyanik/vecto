sk_sp<SkShader> halation_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,core::EvaluationQuality,
    const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  const auto highlights=light_highlights(target,input,effect,metrics);
  if (!highlights) return nullptr;
  return distance_light_shader(target,effect,bounds,scale,highlights,input,metrics);
}
