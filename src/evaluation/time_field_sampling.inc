// Pure clock evaluation: no playback history, frame stepping or mutable RNG.
std::uint32_t time_field_rank(const TimeFieldSettings& time, FieldSampleIndex member) noexcept {
  const auto count = std::max(1u, member.count);
  const auto index = std::min(member.index, count - 1);
  switch (time.order) {
    case TimeFieldOrder::forward: return index;
    case TimeFieldOrder::reverse: return count - 1 - index;
    case TimeFieldOrder::center_out: {
      const auto center = (count - 1) / 2;
      return index <= center ? 2 * (center - index) : 2 * (index - center) - 1;
    }
    case TimeFieldOrder::random: {
      // A seeded bijection keeps every rank unique without per-sample allocation.
      std::uint64_t stride = hash32(static_cast<std::uint32_t>(time.seed)) % count;
      while (std::gcd(stride, std::uint64_t(count)) != 1) ++stride;
      return static_cast<std::uint32_t>((stride * index + hash32(time.seed ^ 0x57a31u)) % count);
    }
  }
  return index;
}

double time_field_wave(const TimeFieldSettings& time, double cycle, double progress) noexcept {
  const double p = time.reverse ? 1.0 - progress : progress;
  switch (time.mode) {
    case TimeFieldMode::once:
    case TimeFieldMode::repeat: return p;
    case TimeFieldMode::ping_pong: {
      // Holds share the full period. Oversubscribed holds are proportionally
      // limited here, never by modifying another authored/animated parameter.
      const double total = time.hold_low + time.hold_high;
      const double scale = total > 0 ? std::min(1.0, time.period * .999999 / total) : 1.0;
      const double low = time.hold_low * scale / time.period;
      const double high = time.hold_high * scale / time.period;
      const double travel = (1.0 - low - high) / 2.0;
      if (p <= low) return 0.0;
      if (p < low + travel) return (p - low) / travel;
      if (p <= low + travel + high) return 1.0;
      return clamp01((1.0 - p) / travel);
    }
    case TimeFieldMode::oscillate: return (1.0 - std::cos(2.0 * kPi * p)) / 2.0;
    case TimeFieldMode::pulse: {
      if (time.duty >= 1.0) return 1.0;
      if (p >= time.duty) return 0.0;
      const double fade = time.duty * time.smoothing * .5;
      if (fade <= 0.0) return 1.0;
      const double edge = clamp01(std::min(p, time.duty - p) / fade);
      return edge * edge * (3.0 - 2.0 * edge);
    }
    case TimeFieldMode::random_hold: {
      const auto value = [&](double offset) {
        const double ordinal = time.reverse ? -cycle - offset : cycle + offset;
        const auto bits = static_cast<std::uint32_t>(std::fmod(std::fmod(ordinal, 4294967296.0) + 4294967296.0, 4294967296.0));
        return random_unit(time.seed, bits, 173);
      };
      const double blend = time.smoothing > 0 ? clamp01((progress - 1.0 + time.smoothing) / time.smoothing) : 0.0;
      return std::lerp(value(0), value(1), blend * blend * (3.0 - 2.0 * blend));
    }
  }
  return 0.0;
}

double sample_time_field(const TimeFieldSettings& time, double seconds, std::uint32_t identity,
                         FieldSampleIndex member) noexcept {
  double delay = time.stagger * time_field_rank(time, member);
  if (time.stagger_mode == TimeFieldStagger::total_spread && member.count > 1) delay /= member.count - 1;
  const double clock = (seconds - time.start - delay) / time.period + time.phase +
      random_unit(time.seed, identity, 149) * time.random_phase;
  const double cycles = time.mode == TimeFieldMode::once ? 1.0 : double(time.repeats);
  const auto boundary = [&](TimeFieldBoundary mode) {
    if (mode == TimeFieldBoundary::zero) return 0.0;
    if (mode == TimeFieldBoundary::first) return time_field_wave(time, 0, 0);
    return time_field_wave(time, std::max(1.0, cycles) - 1.0, 1.0);
  };
  double value;
  if (clock < 0) value = boundary(time.before);
  else if (cycles > 0 && clock >= cycles) value = boundary(time.after);
  else value = time_field_wave(time, std::floor(clock), clock - std::floor(clock));
  if (time.levels > 1) value = std::round(value * (time.levels - 1)) / (time.levels - 1);
  return clamp01(value);
}
