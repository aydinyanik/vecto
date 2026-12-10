// Bounded reconstruction sharpening, after the aperture convolution. Clamping
// to the local range prevents new ringing, negative halos and HDR clipping.
sk_sp<SkShader> lens_detail_shader(const sk_sp<SkShader>& image, const sk_sp<SkShader>& radius,
    const sk_sp<SkShader>& aperture_mean, double sharpness, double cell_scale) {
  if (sharpness <= 0) return image;
  static const auto runtime = effect_field_runtime(R"(
    uniform shader image;
    uniform shader radiusMap;
    uniform shader apertureMean;
    uniform float strength;
    uniform float cellScale;
    half4 main(float2 p) {
      float4 center = float4(image.eval(p));
      float radius = max(0.0,radiusMap.eval(p).r);
      if (radius < .001) return half4(center);
      float3 energy = float3(apertureMean.eval(float2(.5)).rgb);
      if (max(energy.r,max(energy.g,energy.b)) <= 1e-12) return half4(center);
      float step = clamp(radius*cellScale,1.0,8.0);
      float4 low = center, high = center, average = float4(0);
      for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        float4 value = x==0 && y==0 ? center : float4(image.eval(p+float2(x,y)*step));
        low = min(low,value); high = max(high,value);
        average += value * (x==0 ? 2.0 : 1.0) * (y==0 ? 2.0 : 1.0);
      }
      float4 result = clamp(center + strength*min(radius,1.0)*(center-average/16.0),low,high);
      result.rgb = float3(energy.r>1e-12 ? result.r : center.r,
                         energy.g>1e-12 ? result.g : center.g,
                         energy.b>1e-12 ? result.b : center.b);
      float alpha = clamp(min(energy.r,min(energy.g,energy.b))>1e-12 ? result.a : center.a,0.0,1.0);
      return half4(alpha>0.0 ? result.rgb : float3(0),alpha);
    }
  )");
  if (!runtime || !image || !radius || !aperture_mean) return {};
  SkRuntimeEffectBuilder builder(runtime);
  builder.child("image") = image; builder.child("radiusMap") = radius;
  builder.child("apertureMean") = aperture_mean;
  builder.uniform("strength") = float(sharpness);
  builder.uniform("cellScale") = float(cell_scale);
  return builder.makeShader();
}
