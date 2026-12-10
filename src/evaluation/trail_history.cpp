#include "trail_evaluator.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>
#include <set>

namespace vecto::core {
namespace {
double separation(Point a, Point b) { return std::hypot(b.x - a.x, b.y - a.y); }
TrailSample mix(const TrailSample& a, const TrailSample& b, double t) {
  return {{std::lerp(a.position.x, b.position.x, t), std::lerp(a.position.y, b.position.y, t)},
          std::lerp(a.frame, b.frame, t)};
}
void trim_distance(TrailStrand& strand, double maximum) {
  maximum = std::max(0.0, maximum);
  while (strand.samples.size() > 1 && strand.length > maximum) {
    const auto segment = separation(strand.samples[0].position, strand.samples[1].position);
    const auto remove = strand.length - maximum;
    if (segment <= remove + 1e-9) {
      strand.samples.pop_front();
      strand.length = std::max(0.0, strand.length - segment);
    } else {
      strand.samples.front() = mix(strand.samples[0], strand.samples[1], remove / segment);
      strand.length = maximum;
    }
  }
}
void trim_time(TrailStrand& strand, double first) {
  while (strand.samples.size() > 1 && strand.samples[1].frame <= first) {
    strand.length = std::max(0.0, strand.length - separation(strand.samples[0].position, strand.samples[1].position));
    strand.samples.pop_front();
  }
  if (strand.samples.size() > 1 && strand.samples.front().frame < first) {
    const auto next = mix(strand.samples[0], strand.samples[1],
        (first - strand.samples[0].frame) / (strand.samples[1].frame - strand.samples[0].frame));
    strand.length = std::max(0.0, strand.length - separation(strand.samples.front().position, next.position));
    strand.samples.front() = next;
  }
}
} // namespace

double trail_field_number(const TrailFieldSamplers& fields, std::string_view id, double base,
    double low, double high, Point local, std::uint32_t index, std::uint32_t count) {
  const auto found = fields.find(id);
  const double value = found == fields.end() ? base : found->second.evaluate(base, local, index, {}, {index, count}, id).weighted();
  return std::isfinite(value) ? std::clamp(value, low, high) : base;
}

TrailFieldSamplers prepare_trail_fields(const EvalContext& eval, const Document& document, const GenerateModifierIntent& generate,
    AffineTransform inv) {
  TrailFieldSamplers result;
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) \
  if (auto layers = field_layers_for_target(generate.field_assignments, "trail." #M); !layers.empty()) \
    result.emplace("trail." #M, prepare_field_stack_sampler(eval, document, inv, layers));
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
  return result;
}

void advance_trail_history(TrailHistory& history, const GenerateModifierIntent& generate,
    std::span<const TrailSourcePoint> points, double frame, double fps,
    AffineTransform inv, const TrailFieldSamplers& fields) {
  if (history.frame == frame) return; // References can evaluate the same source twice.
  if (history.trace != generate.trail.trace || (history.frame && frame != *history.frame + 1)) history = {};
  history.trace = generate.trail.trace;
  history.frame = frame;
  history.overflow = points.size() > 4096;
  if (history.overflow) { history.strands.clear(); return; }
  std::set<std::string_view> present;
  std::size_t sample_count{};
  for (std::size_t index = 0; index < points.size(); ++index) {
    const auto& point = points[index];
    present.insert(point.identity);
    auto& strand = history.strands[point.identity];
    const auto local = transform_point(inv, point.position);
    const auto& base = generate.trail;
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) \
    const double M = trail_field_number(fields, "trail." #M, base.M, LOW, HIGH, local, \
        static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(points.size()));
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
    (void)smoothing; (void)thickness;
    const bool first = strand.samples.empty();
    const double travelled = first ? 0 : separation(strand.previous, point.position);
    const bool jump = !first && teleport_distance > 0 && travelled > teleport_distance;
    if (first || jump) {
      strand = {};
      strand.samples.push_back({point.position, frame});
    } else {
      const double speed = travelled * fps;
      const double weight = speed_smoothing > 0 ? -std::expm1(-1 / (fps * speed_smoothing)) : 1;
      strand.filtered_speed = std::lerp(strand.filtered_speed, speed, weight);
      strand.length += travelled;
      strand.samples.push_back({point.position, frame});
      // Preserve the start and end times of a stationary run. Its interior has
      // no geometry and therefore needs no additional retained allocations.
      if (strand.samples.size() > 2) {
        const auto n = strand.samples.size();
        if (strand.samples[n-3].position == point.position && strand.samples[n-2].position == point.position)
          strand.samples.erase(strand.samples.end() - 2);
      }
      strand.maximum_length = std::numeric_limits<double>::infinity();
      if (base.length_mode == TrailLengthMode::time) trim_time(strand, frame - lifetime * fps);
      if (base.length_mode == TrailLengthMode::distance) strand.maximum_length = distance;
      if (base.length_mode == TrailLengthMode::speed) {
        const double mapped = evaluate_spline_profile(base.speed_remap,
            std::clamp(strand.filtered_speed / reference_speed, 0.0, 1.0)).value_or(0);
        strand.maximum_length = std::clamp(mapped, 0.0, 1.0) * reference_speed * response;
        if (base.limit_speed_distance) strand.maximum_length = std::min(strand.maximum_length, distance);
      }
      if (base.retract_at_rest && speed <= stop_threshold) {
        // A zero instantaneous speed must not collapse a Speed trail before
        // its explicit rest retraction has had a chance to run.
        if (base.length_mode == TrailLengthMode::speed)
          strand.maximum_length = base.limit_speed_distance ? distance : std::numeric_limits<double>::infinity();
        if (strand.rest_frames == 0) strand.rest_length = strand.length;
        strand.rest_frames += 1;
        strand.maximum_length = std::min(strand.maximum_length,
            strand.rest_length * std::max(0.0, 1 - strand.rest_frames / (retraction_time * fps)));
      } else strand.rest_frames = 0;
      trim_distance(strand, strand.maximum_length);
    }
    strand.previous = point.position;
    strand.previous_frame = frame;
    sample_count += strand.samples.size();
    if (sample_count > 200000) { history.overflow = true; history.strands.clear(); return; }
  }
  std::erase_if(history.strands, [&](const auto& item) { return !present.contains(item.first); });
}
} // namespace vecto::core
