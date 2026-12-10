sk_sp<SkShader> runtime_blend_paint_shader(
    const core::EvaluatedBlendPaintProgram& program,
    core::EvaluationQuality quality, const SkCanvas& canvas) {
  const auto effect = blend_paint_effect(program.color_space, program.longest_hue_route);
  if (!effect) return {};
  auto source_a = runtime_material_shader(
      program.source_a.material, program.source_a.color,
      program.source_a.mapping_bounds, program.source_a.mapping_world,
      quality, canvas);
  auto source_b = runtime_material_shader(
      program.source_b.material, program.source_b.color,
      program.source_b.mapping_bounds, program.source_b.mapping_world,
      quality, canvas);
  if (!source_a || !source_b) return {};
  SkRuntimeShaderBuilder builder(effect);
  builder.child("sourceA") = std::move(source_a);
  builder.child("sourceB") = std::move(source_b);
  builder.uniform("amount") = static_cast<float>(
      std::clamp(program.amount, 0.0, 1.0));
  return builder.makeShader();
}
