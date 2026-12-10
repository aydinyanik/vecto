// Fixed-size uniforms: editing a point updates paint without uploading geometry,
// rasterizing a color field, or reading pixels back from the GPU.
sk_sp<SkShader> freeform_gradient_shader(const core::FillMaterialIntent& material,
    core::Rect bounds) {
  static const auto effect = SkRuntimeEffect::MakeForShader(SkString((
      std::string(gradient_color_space_source()) + R"(
    uniform float2 map0;
    uniform float2 map1;
    uniform float2 map2;
    uniform float count;
    uniform float colorSpace;
    uniform float2 points[16];
    uniform float4 colors[16];
    uniform float4 coordinates[16];
    half4 main(float2 p) {
      float2 uv = float2(dot(map0,p),dot(map1,p))+map2;
      float4 sum = float4(0);
      float total = 0, hueWeight = 0;
      bool polar = colorSpace<0.5 || (colorSpace>2.5 && colorSpace<3.5);
      float neutral = colorSpace<0.5 ? 1e-6 : 1e-4;
      for (int i=0; i<16; ++i) {
        if (float(i)>=count) break;
        float2 delta=uv-points[i];
        if (all(equal(uv,points[i]))) return half4(colors[i]);
        float weight=1.0/(dot(delta,delta)+1e-12);
        float4 value=coordinates[i];
        float contribution=weight*value.a;
        sum.xy+=contribution*value.xy;
        if (!polar || value.y>=neutral) { sum.z+=contribution*value.z; hueWeight+=contribution; }
        sum.a+=contribution; total+=weight;
      }
      if (total<=0 || sum.a<=0) return half4(0);
      float3 value=sum.xyz/sum.a;
      if (polar) value.z=hueWeight>0 ? sum.z/hueWeight : 0;
      float alpha=sum.a/total;
      return half4(gradientCoordinatesRgb(value,colorSpace)*alpha,alpha);
    })").c_str())).effect;
  if (!effect || material.freeform_points.size() < 4U || material.freeform_points.size() > 16U) return {};
  const core::AffineTransform normalization{
      bounds.width == 0.0 ? 0.0 : 1.0 / bounds.width, 0.0, 0.0,
      bounds.height == 0.0 ? 0.0 : -1.0 / bounds.height,
      bounds.width == 0.0 ? .5 : -bounds.x / bounds.width,
      bounds.height == 0.0 ? .5 : (bounds.y + bounds.height) / bounds.height};
  const auto map = core::compose(material.mapping_transform, normalization);
  std::array<const core::FreeformGradientPoint*, 16> ordered{};
  for (std::size_t i = 0; i < material.freeform_points.size(); ++i) ordered[i] = &material.freeform_points[i];
  std::sort(ordered.begin(), ordered.begin() + static_cast<std::ptrdiff_t>(material.freeform_points.size()),
      [](const auto* a, const auto* b) { return a->id.text() < b->id.text(); });
  std::array<float, 32> points{};
  std::array<float, 64> colors{};
  std::array<float, 64> coordinates{};
  const auto prepared = core::freeform_gradient_coordinates(material);
  for (std::size_t i = 0; i < material.freeform_points.size(); ++i) {
    const auto& point = *ordered[i];
    const auto color = core::color_in_space(point.color, core::ColorSpace::linear_srgb);
    const double alpha = color.alpha * point.opacity;
    points[2*i] = static_cast<float>(point.uv.x); points[2*i+1] = static_cast<float>(point.uv.y);
    colors[4*i] = static_cast<float>(color.red * alpha); colors[4*i+1] = static_cast<float>(color.green * alpha);
    colors[4*i+2] = static_cast<float>(color.blue * alpha); colors[4*i+3] = static_cast<float>(alpha);
    const auto index = static_cast<std::size_t>(ordered[i] - material.freeform_points.data());
    for (std::size_t channel = 0; channel < 4U; ++channel)
      coordinates[4*i+channel] = static_cast<float>(prepared[index][channel]);
  }
  SkRuntimeShaderBuilder builder(effect);
  builder.uniform("map0") = std::array<float, 2>{static_cast<float>(map.a), static_cast<float>(map.c)};
  builder.uniform("map1") = std::array<float, 2>{static_cast<float>(map.b), static_cast<float>(map.d)};
  builder.uniform("map2") = std::array<float, 2>{static_cast<float>(map.tx), static_cast<float>(map.ty)};
  builder.uniform("count") = static_cast<float>(material.freeform_points.size());
  builder.uniform("colorSpace") = static_cast<float>(material.interpolation);
  builder.uniform("points").set(points.data(), static_cast<int>(points.size()));
  builder.uniform("colors").set(colors.data(), static_cast<int>(colors.size()));
  builder.uniform("coordinates").set(coordinates.data(), static_cast<int>(coordinates.size()));
  return builder.makeShader();
}
