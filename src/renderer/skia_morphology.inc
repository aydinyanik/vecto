// Dense square morphology in O(log radius) GPU passes. Each level holds a full
// neighborhood of radius 2^k-1; nine overlapping reads extend it to any radius
// before the next level. This also covers small isolated details at large radii.
// Consume levels as they are built: only two reusable scratch surfaces survive.
bool draw_morphology_effect(SkSurface& output, const core::EvaluatedEffect& effect,
    core::Rect bounds, double scale, const sk_sp<SkImage>& input, SceneDrawMetrics& metrics) {
  static const std::string reduction = std::string(kLightAlphaSksl) + R"(
    uniform shader levelImage;
    uniform int erode; uniform int alphaOnly;
    half4 combine(half4 a, half4 b) {
      if (alphaOnly != 0) return (erode != 0 ? b.a < a.a : b.a > a.a) ? b : a;
      return erode != 0 ? min(a,b) : max(a,b);
    }
    half4 neighborhood(float2 p, float offset) {
      half4 value = levelImage.eval(p);
      if (offset <= 0) return value;
      for (int y=-1; y<=1; ++y) for (int x=-1; x<=1; ++x)
        value = combine(value,levelImage.eval(p+float2(x,y)*offset));
      return value;
    }
  )";
  static const auto grow = effect_field_runtime((reduction + R"(
    uniform float offset;
    half4 main(float2 p) { return neighborhood(p,offset); }
  )").c_str());
  static const auto sample = effect_field_runtime((reduction + R"(
    uniform shader original; uniform shader distanceMap;
    uniform float levelRadius; uniform float maximumRadius; uniform int smoothEdges;
    half4 result(float2 p, float radius) {
      if (radius < levelRadius || radius >= 2*levelRadius+1) return half4(0);
      half4 value = neighborhood(p,radius-levelRadius);
      if (alphaOnly == 0) return lightWeight(float4(value)) > 0 ? value : half4(0);
      half4 source = original.eval(p);
      // Zero-alpha light has no coverage to erode and passes through.
      if (erode != 0) return source.a > 0 ? half4(source.rgb*(value.a/source.a),value.a) : source;
      // Opaque interiors and tied coverage keep the original color. Expanded
      // pixels carry one real source sample, never independent RGB maxima.
      return source.a >= value.a ? source : value;
    }
    half4 main(float2 p) {
      float signedRadius = distanceMap.eval(p).r;
      if ((signedRadius < 0) != (erode != 0)) return half4(0);
      float radius = min(abs(signedRadius),maximumRadius);
      if (smoothEdges == 0) return result(p,floor(radius+.5));
      float low = floor(radius), fraction = radius-low;
      half4 value = result(p,low)*half(1-fraction);
      if (fraction > 0) value += result(p,low+1)*half(fraction);
      return value;
    }
  )").c_str());
  // Smooth edges blend two footprints that may come from different levels, so the
  // level draws must add. SkBlendMode::kPlus clamps to 1 and would cap HDR color.
  static const auto add = SkRuntimeEffect::MakeForBlender(SkString("half4 main(half4 s,half4 d){return s+d;}")).effect;
  if (!input || !grow || !sample || !add || scale <= 0) return false;
  const auto distance = effect_parameter(effect, "morphology.distance", effect.morphology.distance, bounds, scale, scale);
  if (!distance) return false;
  double minimum = effect.morphology.distance, maximum = minimum;
  for (const auto& map : effect.parameter_maps) if (map.property == "morphology.distance" && map.pixels) {
    minimum = map.minimum; maximum = map.maximum; break;
  }
  // Angle only matters off the footprint's symmetry; a rotated square leaves the dense passes.
  // Any Aspect (constant or Field-mapped) squashes one axis and halves that symmetry.
  const auto shape = effect.morphology.neighborhood;
  bool has_aspect = effect.morphology.aspect != 0;
  for (const auto& map : effect.parameter_maps) has_aspect = has_aspect || map.property == "morphology.aspect";
  const double period = core::morphology_footprint_period(shape, has_aspect);
  double angle_minimum = effect.morphology.angle, angle_maximum = angle_minimum;
  for (const auto& map : effect.parameter_maps) if (map.property == "morphology.angle" && map.pixels) {
    angle_minimum = map.minimum; angle_maximum = map.maximum; break;
  }
  const bool rotated = period > 0 && (angle_minimum != angle_maximum || std::fmod(angle_minimum, period) != 0);
  // Fringe lengthens one color channel's spread (Alpha Only off).
  const bool light = morphology_light_active(effect);
  double fringe = effect.morphology.alpha_only ? 0 : std::abs(effect.morphology.fringe);
  for (const auto& map : effect.parameter_maps) if (map.property == "morphology.fringe" && !effect.morphology.alpha_only)
    fringe = map.pixels ? std::max(std::abs(map.minimum), std::abs(map.maximum)) : 50.;
  const double longest = std::max(std::abs(minimum), std::abs(maximum))*scale*(1+fringe/100);
  sk_sp<SkShader> angle;
  int angle_steps = 0;
  if (rotated) {
    angle = effect_parameter(effect, "morphology.angle", effect.morphology.angle, bounds, scale);
    if (!angle) return false;
    // Smooth blends footprints whose farthest pixel moves at most one pixel apart.
    const double reach = longest*core::morphology_neighborhood_reach(shape);
    angle_steps = int(std::clamp(std::ceil(period*std::numbers::pi/180*reach), 1., 16384.));
  }
  sk_sp<SkShader> aspect;
  int aspect_steps = 0;
  if (has_aspect) {
    aspect = effect_parameter(effect, "morphology.aspect", effect.morphology.aspect, bounds, scale);
    if (!aspect) return false;
    // Smooth blends aspect steps whose squashed extents differ by at most one pixel.
    const double reach = longest*core::morphology_neighborhood_reach(shape);
    aspect_steps = int(std::clamp(std::ceil(reach), 1., 16384.));
  }
  if (light) {
    const NeighborhoodKernel kernel{.alpha_only = effect.morphology.alpha_only,
        .smooth = effect.morphology.edge_quality == core::MorphologyEdgeQuality::smooth, .shape = shape,
        .angle = angle, .angle_steps = angle_steps, .aspect = aspect, .aspect_steps = aspect_steps};
    return draw_morphology_light(output, input, effect, bounds, scale, distance, kernel, minimum, maximum, metrics) &&
        compensate_morphology_brightness(output, input, effect, bounds, scale, metrics);
  }
  if (shape != core::MorphologyNeighborhood::square || rotated || has_aspect)
    return draw_neighborhood_morphology(output,input,distance,angle,angle_steps,aspect,aspect_steps,
        effect.morphology,minimum,maximum,metrics) &&
        compensate_morphology_brightness(output, input, effect, bounds, scale, metrics);
  const auto shader = [](const sk_sp<SkImage>& image) {
    return image->makeShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions(SkFilterMode::kNearest));
  };
  const auto original = shader(input);
  const int maximum_radius = std::max(input->width(), input->height());
  const auto rect = SkRect::MakeWH(float(input->width()), float(input->height()));
  const bool smooth = effect.morphology.edge_quality == core::MorphologyEdgeQuality::smooth;
  std::array<sk_sp<SkSurface>, 2> scratch;
  output.getCanvas()->clear(SK_ColorTRANSPARENT);
  for (const bool erode : {false, true}) {
    if (erode ? minimum >= 0 : maximum < 0) continue;
    const double extent = std::min(double(maximum_radius), (erode ? -minimum : maximum)*scale);
    const int last_radius = int(smooth ? std::ceil(extent) : std::floor(extent+.5));
    auto level = input;
    int slot = 0;
    for (int radius = 0;; radius = radius*2+1) {
      const auto image = shader(level);
      SkRuntimeEffectBuilder builder(sample);
      builder.child("levelImage") = image; builder.child("original") = original; builder.child("distanceMap") = distance;
      builder.uniform("erode") = int(erode); builder.uniform("alphaOnly") = int(effect.morphology.alpha_only);
      builder.uniform("levelRadius") = float(radius); builder.uniform("maximumRadius") = float(maximum_radius);
      builder.uniform("smoothEdges") = int(smooth);
      SkPaint paint; paint.setShader(builder.makeShader()); paint.setBlender(SkRuntimeEffectBuilder(add).makeBlender());
      if (!paint.getShader()) return false;
      output.getCanvas()->drawRect(rect, paint); ++metrics.draw_calls;
      if (radius*2+1 > last_radius) break;
      if (!scratch[slot]) {
        scratch[slot] = output.makeSurface(working_surface_info(input->width(), input->height()));
        if (!scratch[slot]) return false;
        ++metrics.effect_surface_allocations;
      }
      SkRuntimeEffectBuilder next(grow);
      next.child("levelImage") = image; next.uniform("erode") = int(erode);
      next.uniform("alphaOnly") = int(effect.morphology.alpha_only); next.uniform("offset") = float(radius+1);
      SkPaint reduce; reduce.setShader(next.makeShader()); reduce.setBlendMode(SkBlendMode::kSrc);
      if (!reduce.getShader()) return false;
      scratch[slot]->getCanvas()->drawRect(rect, reduce); ++metrics.draw_calls;
      level = scratch[slot]->makeImageSnapshot();
      if (!level) return false;
      slot = 1-slot;
    }
  }
  return compensate_morphology_brightness(output, input, effect, bounds, scale, metrics);
}
