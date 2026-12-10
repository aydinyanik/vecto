namespace {
AppearanceProbeResult prepare_sampler(const Document& document, const EffectorIntent& effector,
    std::size_t count, const AppearanceProbeResolver& probe) {
  const auto fail = [](std::string text) { return AppearanceProbeResult{{}, "Sampler: " + text}; };
  if (!probe) return fail("appearance sampling is unavailable");
  if (count > 4096) return fail("the sample count exceeds the 4096-member budget");
  const PathIntent* path{};
  for (const auto& child : effector.children)
    if (const auto* candidate = document.find_path(child)) {
      if (path) return fail("use one owned open probe path");
      path = candidate;
    }
  if (!path) return fail("the owned probe path is unavailable");
  const auto world = document.world_matrix(path->id);
  if (!world) return fail("the probe coordinate system is unavailable");
  const auto reference = build_reference(make_editable_path(*path), *world);
  if (reference.contours().size() != 1 || reference.contours().front().closed ||
      reference.contours().front().length <= 0)
    return fail("the probe must have one nonempty open contour");
  const auto& contour = reference.contours().front();
  std::vector<Point> positions;
  positions.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    const double progress = count == 1 ? .5 : double(i) / double(count - 1);
    const auto sample = sample_contour(contour, progress * contour.length);
    if (!sample) return fail("the probe curve cannot be sampled");
    positions.push_back(sample->point);
  }
  return probe(effector.id, positions);
}

double sampler_scalar(Color color, SamplerChannel channel) {
  const auto linear = color_in_space(color, ColorSpace::linear_srgb);
  color = color_in_space(color, ColorSpace::srgb);
  const double r = clamp01(color.red), g = clamp01(color.green), b = clamp01(color.blue);
  const double hi = std::max({r,g,b}), lo = std::min({r,g,b}), delta = hi-lo;
  switch (channel) {
    case SamplerChannel::red: return r;
    case SamplerChannel::green: return g;
    case SamplerChannel::blue: return b;
    case SamplerChannel::alpha: return color.alpha;
    case SamplerChannel::luminance: return clamp01(.2126*linear.red+.7152*linear.green+.0722*linear.blue);
    case SamplerChannel::saturation: return hi > 0 ? delta/hi : 0;
    case SamplerChannel::value: return hi;
    case SamplerChannel::hue: {
      if (delta <= 1e-12) return 0;
      const double hue = hi == r ? (g-b)/delta : hi == g ? (b-r)/delta+2 : (r-g)/delta+4;
      return std::fmod(hue/6+1, 1.0);
    }
  }
  return 0;
}

Color sampler_mix(Color incoming, Color sampled, double strength) {
  incoming = color_in_space(incoming, ColorSpace::linear_srgb);
  sampled = color_in_space(sampled, ColorSpace::linear_srgb);
  const double t = clamp01(strength);
  return {std::lerp(incoming.red, sampled.red, t), std::lerp(incoming.green, sampled.green, t),
      std::lerp(incoming.blue, sampled.blue, t), std::lerp(incoming.alpha, sampled.alpha, t),
      ColorSpace::linear_srgb};
}
} // namespace
