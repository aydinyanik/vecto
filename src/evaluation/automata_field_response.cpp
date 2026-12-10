#include "automata_field_response.hpp"
#include "automata_simulation.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
double AutomataSnapshot::sample(const Uuid& field, const Uuid& population, std::uint32_t member) const noexcept {
  if (population != owner || member >= raw.size()) return -1.0;
  const auto found = fields.find(field.text());
  return found != fields.end() && member < found->second.size() ? found->second[member] : -1.0;
}
double automata_response_value(const AutomataTransition& t, const FieldIntent& field, double seconds) noexcept {
  if (seconds < t.start) return t.from;
  const double progress = t.duration > 0 ? std::clamp((seconds - t.start) / t.duration, 0.0, 1.0) : 1.0;
  // A curve is event-relative easing, not a second static remap of the signal.
  const double eased = progress >= 1 ? 1.0 : progress <= 0 ? 0.0 :
      std::clamp(evaluate_spline_profile(field.remap, progress).value_or(progress), 0.0, 1.0);
  return std::lerp(t.from, t.to, eased);
}
void automata_response_change(AutomataFieldResponse& response, const FieldIntent& field,
    std::span<const double> values, std::span<const std::uint32_t> identities,
    double seconds, std::uint64_t tick, bool reset) {
  response.field = field.id;
  if (response.transitions.size() != values.size()) { response.transitions.resize(values.size()); reset = true; }
  for (std::size_t i = 0; i < values.size(); ++i) {
    auto& transition = response.transitions[i];
    if (reset) { transition = {values[i], values[i], seconds, 0}; continue; }
    if (transition.to == values[i]) continue;
    const double current = automata_response_value(transition, field, seconds);
    const double random = automata_random(static_cast<std::uint64_t>(field.automata.seed), identities[i], tick);
    const double variation = 1.0 + (random * 2.0 - 1.0) * field.automata.variation;
    transition = {current, values[i], seconds + field.automata.delay * variation, field.automata.duration * variation};
  }
}
}  // namespace vecto::core
