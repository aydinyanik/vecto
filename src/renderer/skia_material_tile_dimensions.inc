MaterialRasterDimensions material_raster_dimensions(
    core::Rect bounds, const core::FillMaterialIntent& material,
    core::EvaluationQuality quality) noexcept {
  // SDF and unsupported advanced-Noise configurations retain a bounded CPU
  // fallback. Normal unified Noise bypasses this path through Ganesh SkSL.
  double maximum = 64.0;
  if (material.type == core::FillMaterialType::noise) {
    const bool interactive = quality == core::EvaluationQuality::interactive;
    maximum = interactive ? 96.0 : 256.0;
    if (material.noise.family == core::ScalarNoiseFamily::gabor) {
      maximum = interactive ? 64.0 : 160.0;
    } else if (material.noise.family == core::ScalarNoiseFamily::cellular) {
      if (interactive) {
        maximum = 64.0;
      } else if (material.noise.cellular_output ==
                     core::ScalarNoiseCellularOutput::distance_to_edge ||
                 material.noise.cellular_output ==
                     core::ScalarNoiseCellularOutput::n_sphere_radius) {
        maximum = 128.0;
      }
    }
  }
  const double largest = std::max(bounds.width, bounds.height);
  return {
      std::max(1, static_cast<int>(std::ceil(
          maximum * bounds.width / std::max(largest, 1.0e-12)))),
      std::max(1, static_cast<int>(std::ceil(
          maximum * bounds.height / std::max(largest, 1.0e-12))))};
}
