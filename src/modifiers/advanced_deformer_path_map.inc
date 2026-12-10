// Included by advanced_deformers.cpp inside its anonymous namespace.
BendEvaluationResult map_path(const std::shared_ptr<const CanonicalPath>& input,
                              const BendIntent& intent, Rect scope,
                              const BendEvaluationContext& context) {
  BendEvaluationResult result; result.path = input;
  const double tolerance = tolerance_for(context);
  if (!is_finite(tolerance) || tolerance <= 0.0) {
    result.warning = "advanced deformer tolerance is invalid; input is passed through";
    result.passthrough = true; return result;
  }
  auto output = std::make_shared<CanonicalPath>(); output->fill_rule = input->fill_rule;
  Rect bounds; bool first = true, failed = false, active = false, first_segment = false;
  Point current{}, contour_start{}, mapped_contour_start{};
  auto sampled_intent = intent;
  if (context.field_value) { sampled_intent.noise_strength = 1; sampled_intent.julia.strength = 1; }
  const auto noise_plan = make_noise_plan(sampled_intent);
  const MobiusPointMap mobius_plan{intent, scope};
  const JuliaPointMap julia_plan{sampled_intent, scope,
      intent.kind == DeformerKind::julia && !context.parameter_value};
  PathFieldInfluence field_influence{context, *input, &intent};
  const auto apply_influence = [&](Point source, Point target, double t = 1.0) {
    if (context.field_value && (intent.kind == DeformerKind::noise || intent.kind == DeformerKind::julia)) {
      // One primary Field sample serves both the amount and the Noise/Julia strength.
      const auto [value, amount] = field_influence.value_and_amount(source, t);
      return lerp(source, target, amount * (intent.kind == DeformerKind::julia ? std::clamp(value, 0.0, 1.0) : value));
    }
    return lerp(source, target, field_influence.amount(source, t));
  };
  const auto mapped = [&](Point point, Point tangent = {1.0, 0.0}, double t = 1.0) {
    field_influence.parameters(sampled_intent, point, t);
    // With a primary Field, its one sample at this point also supplies the influence amount.
    std::optional<double> sampled_amount;
    if (intent.kind != DeformerKind::noise && intent.kind != DeformerKind::julia) {
      if (context.field_value) {
        const auto [value, amount] = field_influence.value_and_amount(point, t);
        apply_deformer_field_value(sampled_intent, value);
        sampled_amount = amount;
      } else {
        apply_deformer_field_value(sampled_intent, field_influence.value(point, t));
      }
    }
    const Point target = intent.kind == DeformerKind::noise
        ? map_noise(point, tangent, sampled_intent, scope,
                    context.parameter_value ? make_noise_plan(sampled_intent) : noise_plan, context.host_to_document)
        : intent.kind == DeformerKind::mobius
            ? (context.parameter_value ? MobiusPointMap{sampled_intent, scope} : mobius_plan).map(point)
        : intent.kind == DeformerKind::julia
            ? (context.parameter_value ? JuliaPointMap{sampled_intent, scope}.map(point) : julia_plan.map(point))
        : advanced_deformer_point(point, sampled_intent, scope, context);
    return sampled_amount ? lerp(point, target, *sampled_amount) : apply_influence(point, target, t);
  };
  // Emergency resource guard, not a quality tier or approximation target.
  constexpr std::size_t maximum_segments = 1U << 20U;
  const auto reserve_segment = [&] {
    if (result.subdivided_segments >= maximum_segments) { failed = true; return false; }
    ++result.subdivided_segments; return true;
  };
  const auto emit_cubic = [&](Point control1, Point control2, Point endpoint) {
    if (!finite_point(control1) || !finite_point(control2) || !finite_point(endpoint) ||
        !reserve_segment()) { failed = true; return; }
    output->elements.push_back({PathVerb::cubic, {control1, control2, endpoint}});
    include_point(bounds, first, control1); include_point(bounds, first, control2); include_point(bounds, first, endpoint);
  };
  const auto flatten = [&](const std::function<Point(double)>& source, double speed_bound) {
    const auto source_sample = [&](double t) {
      constexpr double epsilon = 1.0e-5;
      const double before = std::max(0.0, t - epsilon);
      const double after = std::min(1.0, t + epsilon);
      return std::pair{source(t), sub(source(after), source(before))};
    };
    const auto map_at = [&](double t) {
      const auto [point, tangent] = source_sample(t); return mapped(point, tangent, t);
    };
    const Point first_point = map_at(0.0), last_point = map_at(1.0);
    if (!finite_point(first_point) || !finite_point(last_point)) { failed = true; return; }
    if (first_segment) {
      mapped_contour_start = first_point;
      output->elements.back().points[0] = first_point;
      include_point(bounds, first, first_point);
      first_segment = false;
    }
    if (intent.kind != DeformerKind::noise && intent.kind != DeformerKind::julia) {
      auto recurse = [&](auto&& self, double t0, Point p0, double t1, Point p1,
                         Point middle) -> void {
        if (failed) return;
        const double span = t1 - t0;
        const Point q1 = map_at(t0 + span * 0.25), q3 = map_at(t0 + span * 0.75);
        if (!finite_point(q1) || !finite_point(middle) || !finite_point(q3)) {
          failed = true; return;
        }
        const auto controls = mapped_cubic_controls(map_at, t0, t1, p0, p1);
        double deviation = 0;
        for (int sample = 1; sample < 8; ++sample) {
          const double t = double(sample) / 8;
          const auto difference = sub(map_at(t0 + span * t), cubic_point(p0, controls[0], controls[1], p1, t));
          deviation = std::max(deviation, std::hypot(difference.x, difference.y));
        }
        const double middle_t = (t0 + t1) * 0.5;
        const Point middle_source = source(middle_t);
        field_influence.parameters(sampled_intent, middle_source, middle_t);
        const auto& radial = context.parameter_value ? sampled_intent : intent;
        bool resolve_inversion_center = intent.kind == DeformerKind::mobius &&
            (context.parameter_value ? MobiusPointMap{sampled_intent, scope} : mobius_plan)
                .needs_refinement(middle_source,
                                        speed_bound * span * 0.5, tolerance);
        if (intent.kind == DeformerKind::circle_inversion) {
          const Point center{scope.x + radial.radial_center.x * scope.width,
                             scope.y + radial.radial_center.y * scope.height};
          const Point delta = sub(middle_source, center);
          const double core = radial.radial_radius * std::min(scope.width, scope.height) *
                              radial.inversion_center_limit;
          const double distance = std::hypot(delta.x, delta.y);
          const double travel = speed_bound * span * 0.5;
          // A Bezier derivative bound prevents sparse probes missing a narrow
          // excursion near the center, including collinear center crossings.
          resolve_inversion_center = travel > 0.25 * std::max(core, distance);
          // At the core boundary the radial derivative reverses. Sparse probes
          // can miss that extremum even on a straight line. Its maximum map
          // gain bounds the unresolved excursion in output-space units.
          if (std::abs(distance - core) <= travel) {
            const double gain = std::lerp(1.0,
                1.0 / (radial.inversion_center_limit * radial.inversion_center_limit),
                radial.inversion_strength);
            resolve_inversion_center |= travel * gain > tolerance;
          }
        }
        if (deviation > tolerance || resolve_inversion_center) {
          const double split_t = (t0 + t1) * 0.5;
          if (split_t == t0 || split_t == t1) { failed = true; return; }
          self(self, t0, p0, split_t, middle, q1);
          self(self, split_t, middle, t1, p1, q3);
        } else emit_cubic(controls[0], controls[1], p1);
      };
      recurse(recurse, 0.0, first_point, 1.0, last_point, map_at(0.5)); return;
    }
    struct Interval final { double t0, t1; Point p0, p1, q1, middle, q3; };
    struct CubicLeaf final { double t1; Point control1, control2, endpoint; };
    std::vector<Interval> pending{{0.0, 1.0, first_point, last_point,
        map_at(0.25), map_at(0.5), map_at(0.75)}};
    std::vector<CubicLeaf> leaves;
    while (!pending.empty() && !failed) {
      if (pending.size() + leaves.size() >
          maximum_segments - std::min(maximum_segments, result.subdivided_segments)) {
        failed = true; break;
      }
      std::vector<Point> source_points(pending.size() * 4), tangents(source_points.size());
      std::vector<Point> mapped_points(source_points.size());
      for (std::size_t index = 0; index < pending.size(); ++index) {
        const auto& interval = pending[index]; const double span = interval.t1 - interval.t0;
        for (int eighth = 0; eighth < 4; ++eighth) {
          constexpr double positions[]{0.125, 0.375, 0.625, 0.875};
          const auto sample = source_sample(interval.t0 + span * positions[eighth]);
          source_points[index * 4 + eighth] = sample.first;
          tangents[index * 4 + eighth] = sample.second;
        }
      }
      if (context.parameter_value) {
        for (std::size_t index = 0; index < source_points.size(); ++index) {
          const auto& interval = pending[index / 4];
          const double t = std::lerp(interval.t0, interval.t1, (double(index % 4) * 2 + 1) / 8);
          mapped_points[index] = mapped(source_points[index], tangents[index], t);
        }
      } else if (intent.kind == DeformerKind::julia) {
        for (std::size_t index = 0; index < source_points.size(); ++index)
          mapped_points[index] = julia_plan.map(source_points[index]);
      } else map_noise_batch(source_points, tangents, mapped_points, sampled_intent, scope, noise_plan, context.host_to_document);
      if (!context.parameter_value && (context.influence || context.component_influence || context.field_value))
        for (std::size_t index = 0; index < mapped_points.size(); ++index) {
          const auto& interval = pending[index / 4];
          const double t = std::lerp(interval.t0, interval.t1, (double(index % 4) * 2 + 1) / 8);
          mapped_points[index] = apply_influence(source_points[index], mapped_points[index], t);
        }
      std::vector<Interval> next; next.reserve(pending.size() * 2);
      for (std::size_t index = 0; index < pending.size(); ++index) {
        const auto& interval = pending[index]; const Point* eighths = mapped_points.data() + index * 4;
        if (!std::ranges::all_of(std::span<const Point>{eighths, 4}, finite_point) ||
            !finite_point(interval.q1) || !finite_point(interval.middle) || !finite_point(interval.q3)) {
          failed = true; break;
        }
        const auto fitted = geometry::interpolate_cubic_quarters(
            interval.p0, interval.q1, interval.q3, interval.p1);
        const Point control1 = fitted[1], control2 = fitted[2];
        const auto error_at = [&](Point mapped_point, double t) {
          const Point fitted = cubic_point(interval.p0, control1, control2, interval.p1, t);
          return std::hypot(mapped_point.x - fitted.x, mapped_point.y - fitted.y);
        };
        const double deviation = std::max({error_at(eighths[0], 0.125),
            error_at(eighths[1], 0.375), error_at(interval.middle, 0.5),
            error_at(eighths[2], 0.625), error_at(eighths[3], 0.875)});
        bool resolve_julia = false;
        if (intent.kind == DeformerKind::julia) {
          const double middle_t = (interval.t0 + interval.t1) * .5;
          const Point middle = source(middle_t);
          field_influence.parameters(sampled_intent, middle, middle_t);
          resolve_julia = context.parameter_value
              ? JuliaPointMap{sampled_intent, scope}.needs_refinement(
                    middle, speed_bound * (interval.t1 - interval.t0) * .5)
              : julia_plan.needs_refinement(middle, speed_bound * (interval.t1 - interval.t0) * .5);
        }
        if (deviation <= tolerance && !resolve_julia)
          leaves.push_back({interval.t1, control1, control2, interval.p1});
        else {
          const double middle_t = (interval.t0 + interval.t1) * 0.5;
          if (middle_t == interval.t0 || middle_t == interval.t1) { failed = true; break; }
          next.push_back({interval.t0, middle_t, interval.p0, interval.middle,
                          eighths[0], interval.q1, eighths[1]});
          next.push_back({middle_t, interval.t1, interval.middle, interval.p1,
                          eighths[2], interval.q3, eighths[3]});
        }
      }
      pending = std::move(next);
    }
    std::ranges::sort(leaves, {}, &CubicLeaf::t1);
    for (const auto& leaf : leaves) emit_cubic(leaf.control1, leaf.control2, leaf.endpoint);
  };
  for (std::size_t element_index = 0; element_index < input->elements.size(); ++element_index) {
    const auto& element = input->elements[element_index];
    field_influence.element(element_index);
    const auto first_output = output->elements.size();
    if (failed) break;
    if (element.verb == PathVerb::move) {
      current = contour_start = element.points[0]; active = true; first_segment = true;
      const Point point = mapped(current);
      if (!finite_point(point)) { failed = true; break; }
      mapped_contour_start = point;
      output->elements.push_back({PathVerb::move, {point, {}, {}}});
    } else if (element.verb == PathVerb::line && active) {
      const Point begin = current, end = element.points[0];
      flatten([=](double t) { return lerp(begin, end, t); },
              std::hypot(end.x - begin.x, end.y - begin.y)); current = end;
    } else if (element.verb == PathVerb::quadratic && active) {
      const Point begin = current, control = element.points[0], end = element.points[1];
      flatten([=](double t) { return quadratic(begin, control, end, t); },
              2.0 * std::max(std::hypot(control.x - begin.x, control.y - begin.y),
                             std::hypot(end.x - control.x, end.y - control.y))); current = end;
    } else if (element.verb == PathVerb::cubic && active) {
      const Point begin = current, c1 = element.points[0], c2 = element.points[1], end = element.points[2];
      flatten([=](double t) { return cubic_point(begin, c1, c2, end, t); },
              3.0 * std::max({std::hypot(c1.x - begin.x, c1.y - begin.y),
                             std::hypot(c2.x - c1.x, c2.y - c1.y),
                             std::hypot(end.x - c2.x, end.y - c2.y)})); current = end;
    } else if (element.verb == PathVerb::close && active) {
      if (current != contour_start) {
        const Point begin = current, end = contour_start;
        flatten([=](double t) { return lerp(begin, end, t); },
                std::hypot(end.x - begin.x, end.y - begin.y));
      }
      if (!output->elements.empty() && output->elements.back().verb == PathVerb::line)
        output->elements.back().points[0] = mapped_contour_start;
      else if (!output->elements.empty() && output->elements.back().verb == PathVerb::cubic)
        output->elements.back().points[2] = mapped_contour_start;
      output->elements.push_back({PathVerb::close, {}}); current = contour_start;
    }
    inherit_selection(*input, element_index, *output, first_output);
  }
  if (failed) {
    result.path = input; result.subdivided_segments = 0; result.passthrough = true;
    result.warning = std::string(deformer_kind_name(intent.kind)) +
        " numerical evaluation exhausted its subdivision budget; input is passed through";
    return result;
  }
  output->bounds = first ? Rect{} : bounds; result.path = std::move(output); return result;
}
