bool draw_temporal_motion(SkSurface& destination,const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input,core::Rect bounds,double scale,SceneDrawMetrics& metrics) {
  static const auto runtime=effect_field_runtime((std::string(temporal_time_source())+temporal_pose_source()+R"(
    uniform shader sourceImage;
    float4 main(float2 p) {
      float2 time=temporalTime(p);if(time.y==0) return float4(0);
      TimeInterval interval=temporalInterval(time.x);
      float3 x=temporalPoseX(interval).xyz,y=temporalPoseY(interval).xyz;
      float determinant=x.x*y.y-x.y*y.x;
      if(abs(determinant)<1e-12) return float4(0);
      float2 q=p/rasterScale+origin-float2(x.z,y.z);
      q=float2(y.y*q.x-x.y*q.y,x.x*q.y-y.x*q.x)/determinant;
      return float4(sourceImage.eval((q-origin)*rasterScale));
    }
  )").c_str());
  if (!runtime || !input) return false;
  const auto offset=temporal_parameter(effect,"temporal_shift.offset",effect.temporal_shift.offset,bounds,scale);
  const auto motion=temporal_pose_data(effect);if (!offset.grid || !motion.grid) return false;
  SkRuntimeEffectBuilder builder(runtime);
  bind_temporal_time(builder,effect,offset,effect.temporal_motion.front().frame,effect.temporal_motion.back().frame);
  temporal_pose_uniforms([&](const char* name,const auto& value) {
    if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(value)>>) builder.uniform(name)=value;
    else builder.uniform(name).set(value.data(),int(value.size()));
  },effect,motion,bounds,scale);
  builder.child("motionData")=motion.grid;
  builder.child("sourceImage")=input->makeRawShader(SkTileMode::kDecal,SkTileMode::kDecal,SkSamplingOptions(SkFilterMode::kLinear));
  auto shader=builder.makeShader();if (!shader) return false;
  SkPaint paint;paint.setShader(std::move(shader));destination.getCanvas()->drawPaint(paint);
  ++metrics.draw_calls;return true;
}
