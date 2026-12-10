sk_sp<SkShader> exponential_glow_shader(SkSurface& target,const core::EvaluatedEffect& effect,
    core::Rect bounds,double scale,const sk_sp<SkImage>& input,SceneDrawMetrics& metrics) {
  return distance_light_shader(target,effect,bounds,scale,input,input,metrics);
}
