// All kernels operate on premultiplied coordinates. Encode before any filtering
// (including bilinear taps/mip levels), then return to extended linear RGB before
// effect opacity or compositing. The default linear mode needs no extra surfaces.
bool draw_blur_kernel(SkSurface& output, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, core::Rect source_bounds,
    double scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics,
    const sk_sp<SkImage>& flow_guide, const sk_sp<SkImage>& original, const GraphSideImage& slope_source = {}) {
  if (effect.type == core::EffectType::motion_blur) {
    draw_motion_blur_stage(*output.getCanvas(), effect, input, bounds, scale, quality, metrics);
    return true;
  }
  SkPaint paint;
  // A per-pass or otherwise constant Field radius keeps the exact separable Gaussian.
  const auto uniform_radius = effect.type == core::EffectType::gaussian_blur && effect.parameter_maps.size() == 1
      ? uniform_effect_parameter(effect, "blur_radius") : std::nullopt;
  if (effect.type == core::EffectType::slope_blur) {
    paint.setShader(procedural_texture_shader(output, effect, bounds, source_bounds,
        scale, quality, input, metrics, original, slope_source));
    if (!paint.getShader()) return false;
  } else if (effect.type == core::EffectType::flow_blur) {
    paint.setShader(flow_blur_shader(effect, bounds, scale, quality, input, flow_guide, original));
    if (!paint.getShader()) return false;
  } else if (effect.type == core::EffectType::path_blur)
    paint.setShader(path_blur_shader(effect, bounds, scale, input));
  else if (effect.type == core::EffectType::radial_blur)
    paint.setShader(radial_blur_shader(effect, bounds, source_bounds, scale, quality, input));
  else if (!effect.parameter_maps.empty() && !uniform_radius) {
    paint.setShader(spatial_effect_shader(output, effect, bounds, source_bounds,
                                          scale, quality, input, metrics));
    if (!paint.getShader()) return false;
  } else if (effect.type == core::EffectType::gaussian_blur) {
    const float sigma = float(std::min(uniform_radius.value_or(effect.blur_radius), 1.0e6 / 3.0) * scale);
    paint.setImageFilter(SkImageFilters::Blur(sigma, sigma, nullptr));
  } else if (effect.type == core::EffectType::directional_blur)
    paint.setImageFilter(directional_blur_filter(effect, scale));
  if (paint.getShader())
    output.getCanvas()->drawRect(SkRect::MakeWH(float(output.width()), float(output.height())), paint);
  else output.getCanvas()->drawImage(input, 0, 0, SkSamplingOptions{}, &paint);
  ++metrics.draw_calls;
  return true;
}

sk_sp<SkRuntimeEffect> blur_color_runtime(core::BlendColorSpace space) {
  // Two LCH accumulators are necessary: the Cartesian hue vector and independent
  // chroma magnitude. Averaging Lab alone loses the chroma LCH is meant to retain.
  static const auto programs = [] {
    std::array<sk_sp<SkRuntimeEffect>, core::kBlendColorSpaceNames.size()> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
      auto coordinates = static_cast<core::BlendColorSpace>(i);
      if (coordinates == core::BlendColorSpace::oklch) coordinates = core::BlendColorSpace::oklab;
      if (coordinates == core::BlendColorSpace::lch) coordinates = core::BlendColorSpace::lab;
      const auto source = blend_color_sksl(coordinates) + R"(
        uniform shader image; uniform shader chromaImage;
        uniform int operation; uniform int cylindrical;
        float4 main(float2 p) {
          float4 c = image.eval(p);
          if (c.a <= 0.0) return float4(0);
          float3 v = c.rgb / c.a;
          if (operation != 2) {
            v = blendToCoordinates(v);
            if (operation == 1) v = float3(length(v.yz),0,0);
          } else {
            if (cylindrical != 0) {
              float chroma = max(0.0, chromaImage.eval(p).r / c.a);
              float magnitude = length(v.yz);
              // Opposing hues have no meaningful circular mean. Stay neutral
              // at cancellation rather than amplify F16 noise into an arbitrary hue.
              v.yz = magnitude > max(1e-7, chroma * .001)
                  ? v.yz * (chroma / magnitude) : float2(0);
            }
            v = blendFromCoordinates(v);
          }
          return float4(v * c.a, c.a);
        }
      )";
      result[i] = effect_field_runtime(source.c_str());
    }
    return result;
  }();
  const auto index = static_cast<std::size_t>(space);
  return index < programs.size() ? programs[index] : nullptr;
}

// `slope_source` is the image an FX Graph wires into a Slope Blur's Source.
bool draw_color_blur_stage(SkSurface& output, const core::EvaluatedEffect& effect,
    const sk_sp<SkImage>& input, core::Rect bounds, core::Rect source_bounds,
    double scale, core::EvaluationQuality quality, SceneDrawMetrics& metrics,
    const GraphSideImage& slope_source = {}) {
  const bool flow = effect.type == core::EffectType::flow_blur;
  const bool bypass =
      (flow && field_support(effect, "flow_blur.length", effect.flow_blur.length) <= 0) ||
      (effect.type == core::EffectType::slope_blur &&
          field_support(effect, "slope_blur.intensity", effect.slope_blur.intensity) <= 0) ||
      (effect.type == core::EffectType::gaussian_blur && field_support(effect, "blur_radius", effect.blur_radius) <= 0) ||
      (effect.type == core::EffectType::directional_blur && field_support(effect, "directional_distance", effect.directional_distance) <= 0) ||
      (effect.type == core::EffectType::radial_blur && field_support(effect, "radial_blur_distance", effect.radial_blur_distance) <= 0) ||
      (effect.type == core::EffectType::path_blur && (effect.path_blur_segments.empty() || effect.path_blur_strength <= 0 ||
          (field_support(effect, "path_blur_distance", effect.path_blur_distance) <= 0 &&
           field_support(effect, "path_blur_radius", effect.path_blur_radius) <= 0))) ||
      (effect.type == core::EffectType::motion_blur && effect.echo_samples.empty());
  // Sharp selects intact colors and composites the source; it does not average
  // color-space coordinates (in particular, cylindrical chroma passes).
  const bool sharp = (effect.type == core::EffectType::radial_blur && effect.radial_blur_sharp) ||
      (effect.type == core::EffectType::slope_blur && effect.slope_blur.mode != core::SlopeBlurMode::blur);
  const auto guide = flow && !bypass
      ? flow_blur_guide(output, effect, bounds, scale, quality, input, metrics) : nullptr;
  if (flow && !bypass && !guide) return false;
  // Object + deformation draws its snapshots in working linear RGB: they are not encoded
  // for the other interpolation spaces yet (FX-012).
  const bool snapshots = effect.type == core::EffectType::motion_blur &&
      effect.motion_blur_mode == core::MotionBlurMode::deformation;
  if (bypass || sharp || snapshots || effect.blur_color_space == core::BlendColorSpace::linear_srgb)
    return draw_blur_kernel(output, effect, input, bounds, source_bounds, scale, quality, metrics, guide, input,
                            slope_source);
  const auto runtime = blur_color_runtime(effect.blur_color_space);
  if (!runtime || !input) return false;
  const bool cylindrical = effect.blur_color_space == core::BlendColorSpace::oklch ||
                           effect.blur_color_space == core::BlendColorSpace::lch;
  const auto transform = [&](SkSurface& surface, const sk_sp<SkImage>& image,
      const sk_sp<SkImage>& chroma, int operation) {
    SkRuntimeEffectBuilder builder(runtime);
    builder.child("image") = image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{});
    builder.child("chromaImage") = chroma
        ? chroma->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{})
        : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("operation") = operation;
    builder.uniform("cylindrical") = int(cylindrical);
    SkPaint paint; paint.setShader(builder.makeShader()); paint.setBlendMode(SkBlendMode::kSrc);
    if (!paint.getShader()) return false;
    surface.getCanvas()->drawRect(SkRect::MakeWH(float(surface.width()), float(surface.height())), paint);
    ++metrics.draw_calls;
    return true;
  };
  const auto filter_coordinates = [&](int operation) -> sk_sp<SkImage> {
    auto encoded = output.makeSurface(working_surface_info(output.width(), output.height()));
    auto filtered = output.makeSurface(working_surface_info(output.width(), output.height()));
    if (!encoded || !filtered) return nullptr;
    metrics.effect_surface_allocations += 2;
    filtered->getCanvas()->clear(SK_ColorTRANSPARENT);
    if (!transform(*encoded, input, nullptr, operation) ||
        !draw_blur_kernel(*filtered, effect, encoded->makeImageSnapshot(), bounds,
                          source_bounds, scale, quality, metrics, guide, input, slope_source)) return nullptr;
    return filtered->makeImageSnapshot();
  };
  const auto coordinates = filter_coordinates(0);
  if (!coordinates) return false;
  const auto chroma = cylindrical ? filter_coordinates(1) : nullptr;
  return (!cylindrical || chroma) && transform(output, coordinates, chroma, 2);
}
