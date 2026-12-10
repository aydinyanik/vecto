  // For a constant falloff, |sample|^(1/p) * (1-age/N) is a line.
  // Its upper envelope gives the exact strongest fading sample in amortized
  // O(history), including Trail -> Spring and serial Echo layers.
  struct TrailLine { double amplitude, intercept, begins, sign; std::size_t age{}; };
  using TrailLines = std::array<TrailLine, kMaxFieldHistoryFrames + 1>;
  static const TrailLine& trail_peak(double input, std::size_t time, std::size_t age,
      const FieldEchoCoefficients& c, TrailLines& lines, std::size_t& head, std::size_t& end) noexcept {
    const double amplitude = c.power == 1 ? std::abs(input) : std::pow(std::abs(input), 1 / c.power);
    TrailLine line{amplitude, amplitude * (c.trail_frames + time), -1e100, std::signbit(input) ? -1. : 1., age};
    while (end > head) {
      const auto& last = lines[end - 1];
      if (amplitude >= last.amplitude) { --end; continue; }
      line.begins = (last.intercept - line.intercept) / (last.amplitude - amplitude);
      if (line.begins <= last.begins) { --end; continue; }
      break;
    }
    if (end == head) line.begins = -1e100;
    lines[end++] = line;
    while (head + 1 < end && lines[head + 1].begins <= time) ++head;
    return lines[head];
  }
  static double trail_sample(const History& before, std::size_t age, std::size_t count,
      const FieldAssignment& layer, const FieldEchoCoefficients& coefficients) noexcept {
    const auto value = [&](std::size_t at) { return layer.mode == FieldLayerMode::value ? before[at].value : before[at].mask; };
    double result = value(age);
    for (std::size_t tap = 1; tap < coefficients.trail_frames && age + tap < count; ++tap) {
      const double raw = value(age + tap);
      if (std::abs(raw) <= std::abs(result)) continue;
      const double candidate = raw * field_trail_weight(coefficients, tap);
      if (std::abs(candidate) > std::abs(result)) result = candidate;
    }
    return result;
  }
  static void history_echo(std::span<const FieldLayerProgram> history, const HistoryPlan& plan,
      std::size_t i, History& result, std::string_view target) {
    const auto count = plan.inputs[i];
    auto& before = history_row<History>(18);
    std::copy_n(result.begin(), count, before.begin());
    const auto& first = history.front().echoes_[i];
    const auto mode = history.front().layers_[i].mode;
    const auto& current = history.front().layers_[i];
    if (plan.outputs[i] == 1 && current.echo_response == FieldEchoResponse::trail) {
      if (current.enabled && (target.empty() || field_assignment_affects(current, target))) {
        if (mode == FieldLayerMode::mask && current.strength != 0)
          for (std::size_t age = 0; age < count; ++age) result[0].unbounded_mask |= before[age].unbounded_mask;
        apply(current, result[0], {}, {}, trail_sample(before, 0, count, current, first));
      }
      return;
    }
    const bool uniform = plan.uniform_echo[i];
    bool unbounded = false;
    for (std::size_t age = 0; age < count; ++age) unbounded |= before[age].unbounded_mask;
    auto& lines = history_row<TrailLines>(0);
    std::size_t head{}, end{};
    double position{}, velocity{};
    auto previous_mode = history[count - 1].layers_[i].mode;
    for (std::size_t time = 0; time < count; ++time) {
      const auto age = count - 1 - time;
      const auto& layer = history[age].layers_[i];
      const auto& c = history[age].echoes_[i];
      double input = layer.mode == FieldLayerMode::value ? before[age].value : before[age].mask;
      if (c.trail_frames && uniform) {
        const auto& peak = trail_peak(input, time, age, c, lines, head, end);
        const double faded = std::max(0., (peak.intercept - peak.amplitude * time) / c.trail_frames);
        const double value = peak.sign * (c.power == 1 ? faded : std::pow(faded, c.power));
        if (std::abs(value) > std::abs(input)) input = value;
      } else if (c.trail_frames) input = trail_sample(before, age, count, layer, c);
      if (!time || previous_mode != layer.mode || !c.spring_frames) { position = input; velocity = 0; }
      else {
        const double offset = position - input;
        position = input + c.xx * offset + c.xv * velocity;
        velocity = c.vx * offset + c.vv * velocity;
      }
      previous_mode = layer.mode;
      if (age >= plan.outputs[i] || !layer.enabled || (!target.empty() && !field_assignment_affects(layer, target))) continue;
      if (layer.mode == FieldLayerMode::mask && layer.strength != 0) result[age].unbounded_mask |= unbounded;
      apply(layer, result[age], {}, {}, position);
    }
  }
