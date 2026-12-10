// Drops the input provenance of a curve parsed from a temporary path.
void forget_sources(Curve& curve) {
  curve.source = nullptr;
  curve.start_site = curve.end_site = {};
  for (auto& segment : curve.segments) segment.source = nullptr;
}

// The anchor of `source` (one contour) at which `property` reads highest: with Fields
// reading membership, a contour holds a set when any of its anchors does.
std::optional<std::size_t> member_anchor(const GenerateEvaluationContext& context, std::string_view property,
                                         double base, Point at, std::uint32_t contour, const CanonicalPath& source) {
  if (!context.fields_read_components) return std::nullopt;
  std::optional<std::size_t> best;
  double highest = -std::numeric_limits<double>::infinity();
  for (std::size_t element = 0; element < source.elements.size(); ++element)
    if (source.elements[element].verb != PathVerb::close)
      if (const double value = context.value(property, base, at, contour, source, element); value > highest) {
        highest = value;
        best = element;
      }
  return best;
}

// Spatial Fields read each contour's controls at its bounds center, so separate
// contours (such as glyphs) follow the Field; noise Strength is read per point.
GenerateModifierIntent contour_flow_intent(const GenerateModifierIntent& intent,
    const GenerateEvaluationContext& context, Point center, std::uint32_t contour, const CanonicalPath& source) {
  GenerateModifierIntent local = intent;
  const auto value = [&](std::string_view property, double base) {
    const auto anchor = member_anchor(context, property, base, center, contour, source);
    return anchor ? context.value(property, base, center, contour, source, *anchor)
                  : context.value(property, base, center, contour);
  };
  local.trail_strength = std::clamp(value(core::kFlowStrength, intent.trail_strength), 0.0, 1.0e9);
  local.trail_noise.frequency = std::clamp(value(core::kScalarNoiseFrequency, intent.trail_noise.frequency), .01, 1.0e9);
  local.trail_copies = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::lround(
      std::clamp(value(core::kFlowCopies, intent.trail_copies), 1.0, 10000.0))));
  core::visit_generate_field_parameters(local, intent,
      [&](auto property, auto, auto& member, auto base, double low, double high, auto) {
    core::assign_modifier_field_value(member, value(property, static_cast<double>(base)), low, high);
  });
  return local;
}

// Constant per-contour offsets use the same join/winding rules as Path Offset.
// Noise is a separate displacement, so disabling it leaves clean parallel copies.
GenerateResult flow_trails(const std::vector<Curve>& curves,
                          const GenerateModifierIntent& base_intent, std::size_t budget,
                          const GenerateEvaluationContext& context) {
  budget = std::min<std::size_t>(budget, 32'768);
  const bool spatial = context.parameter_influence || context.parameter_value;
  const auto map = core::scalar_noise_mapping_transform(base_intent.trail_noise.mapping,
      path_from_curves(curves).bounds, context.host_to_document);
  std::vector<Curve> output;
  std::size_t used{};
  GenerateModifierIntent offset;
  offset.kind = core::GenerateModifierKind::path_offset;
  offset.line_join = base_intent.line_join;
  for (std::size_t contour = 0; contour < curves.size(); ++contour) {
    const auto& curve = curves[contour];
    const auto source = path_from_curves({curve});
    std::optional<GenerateModifierIntent> sampled;
    const Point center{source.bounds.x + source.bounds.width * .5, source.bounds.y + source.bounds.height * .5};
    if (spatial) sampled = contour_flow_intent(base_intent, context, center, static_cast<std::uint32_t>(contour), source);
    // Per-point Strength reads the contour's membership through its member anchor.
    const auto strength_anchor = spatial ? member_anchor(context, core::kFlowStrength, base_intent.trail_strength,
        center, static_cast<std::uint32_t>(contour), source) : std::nullopt;
    const auto& intent = sampled ? *sampled : base_intent;
    for (std::uint32_t copy = 0; copy < intent.trail_copies; ++copy) {
      const double random = random_signed(static_cast<std::int32_t>(copy + 1),
          static_cast<std::int32_t>(contour + 1), intent.trail_seed);
      const double placement = intent.trail_alignment == core::OutlineAlignment::inside
          ? (random - 1.0) * .5 : intent.trail_alignment == core::OutlineAlignment::outside
          ? (random + 1.0) * .5 : random;
      offset.distance = intent.trail_normal_offset + intent.trail_strength * placement;
      Curve trail = curve;
      if (std::abs(offset.distance) > kEpsilon) {
        auto shifted = evaluate_generate({source}, offset, budget - used);
        if (shifted.overflow) return {{}, true};
        if (shifted.paths.empty()) continue;
        auto shifted_curves = curves_from_path(shifted.paths.front().path);
        if (shifted_curves.empty()) continue;
        trail = std::move(shifted_curves.front());
        forget_sources(trail);  // its path is temporary
      }
      // Per-point Strength can be positive anywhere below its envelope.
      const double strength_envelope = spatial && context.maximum_value
          ? context.maximum_value(core::kFlowStrength, base_intent.trail_strength) : intent.trail_strength;
      if (intent.trail_noise_enabled && strength_envelope > 0.0) {
        const auto flattened = flatten_curve(trail);
        if (flattened.size() < 2) continue;
        const std::size_t edges = trail.closed ? flattened.size() : flattened.size() - 1;
        if (edges > (budget - used) / intent.trail_warp_detail) return {{}, true};
        std::vector<Point> points{flattened.front()};
        for (std::size_t edge = 0; edge < edges; ++edge)
          for (std::uint32_t step = 1; step <= intent.trail_warp_detail; ++step)
            points.push_back(lerp(flattened[edge], flattened[(edge + 1) % flattened.size()],
                static_cast<double>(step) / intent.trail_warp_detail));
        if (trail.closed && same(points.front(), points.back())) points.pop_back();
        std::vector<double> lengths{0};
        for (std::size_t index = 1; index < points.size(); ++index)
          lengths.push_back(lengths.back() + distance(points[index - 1], points[index]));
        const double total = lengths.back();
        if (total <= kEpsilon) continue;
        std::vector<Point> warped;
        warped.reserve(points.size());
        for (std::size_t index = 0; index < points.size(); ++index) {
          const Point previous = points[index == 0 ? (trail.closed ? points.size() - 1 : 0) : index - 1];
          const Point next = points[index + 1 == points.size() ? (trail.closed ? 0 : index) : index + 1];
          const Point tangent = unit(sub(next, previous));
          const Point normal{-tangent.y, tangent.x};
          const auto at = static_cast<std::uint32_t>(contour);
          const double strength = !spatial ? intent.trail_strength : std::clamp(strength_anchor
              ? context.value(core::kFlowStrength, base_intent.trail_strength, points[index], at, source, *strength_anchor)
              : context.value(core::kFlowStrength, base_intent.trail_strength, points[index], at), 0.0, 1.0e9);
          const double amount = strength * profile_value(intent, lengths[index] / total) *
              trail_noise(add(points[index], {static_cast<double>(copy) * 13.37,
                  -static_cast<double>(copy) * 7.91}), intent, map);
          warped.push_back(add(points[index], mul(normal, amount)));
        }
        trail = linear_curve(std::move(warped), trail.closed);
      }
      used += trail.segments.size();
      if (used > budget) return {{}, true};
      if (!trail.segments.empty()) output.push_back(std::move(trail));
    }
  }
  return result_from_curves(std::move(output), budget);
}
