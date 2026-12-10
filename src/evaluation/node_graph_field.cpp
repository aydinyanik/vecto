#include "node_graph_field.hpp"
#include "vecto/core/document_intents.hpp"
#include <cmath>

namespace vecto::core {
std::optional<double> GraphFieldContext::sample(const GraphFieldPtr& field, const Uuid& owner,
    std::span<const GraphValue> inputs, std::string& error) {
  if (!field || !field->document) { error = "Field input is unavailable."; return {}; }
  if (!queried_fields_.contains(field->target.text()) && queried_fields_.size() >= 64) {
    error = "Sample Field exceeds the 64 queried Fields per evaluation budget."; return {};
  }
  queried_fields_.insert(field->target.text());
  GraphFieldContext context(*field->document, authored_, frame_, images_, audio_);
  // A Field List samples its layers as one stack.
  if (!field->layers.empty()) return context.sample("list:" + field->identity.text(), field->layers, owner, inputs, error);
  return context.sample(field->target, owner, inputs, error);
}
std::optional<double> GraphFieldContext::sample(const Uuid& target, const Uuid& owner,
    std::span<const GraphValue> inputs, std::string& error) {
  FieldAssignment assignment; assignment.field_id = target;
  return sample(target.text(), std::span(&assignment, 1), owner, inputs, error);
}
std::optional<double> GraphFieldContext::sample(const std::string& key, std::span<const FieldAssignment> layers,
    const Uuid& owner, std::span<const GraphValue> inputs, std::string& error) {
  const auto fail = [&](const char* message) -> std::optional<double> { error = message; return {}; };
  if (inputs.size() != 5) return fail("Sample Field requires five numeric inputs.");
  std::array<double, 5> values{};
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    const auto* value = std::get_if<double>(&inputs[i]);
    if (!value || !std::isfinite(*value) || std::abs(*value) > 100000)
      return fail("Sample Field inputs must be finite Numbers within ±100000.");
    values[i] = *value;
  }
  if (values[2] < 0 || values[3] < 1 || values[4] < 0)
    return fail("Sample Field needs a nonnegative Member Index and Random ID, and Member Count ≥ 1.");
  for (const auto& layer : layers) {
    const auto* field = sampled_.find_field(layer.field_id);
    if (!field) return fail("Sample Field target must be a Field object.");
    if (layers.size() == 1 && !field->enabled) return 0.;
    if (field->kind == FieldKind::particle_property)
      return fail("Particle Property Field requires a Particle Emitter receiver; arbitrary position samples have no particle identity.");
  }
  auto at = samplers_.find(key);
  if (at == samplers_.end()) {
    if (samplers_.size() >= 64) return fail("Sample Field exceeds the 64 prepared Fields per evaluation budget.");
    EvalDiagnostics diagnostics;
    EvalContext eval;
    eval.authored = &authored_; eval.sampled = &sampled_; eval.frame = frame_;
    eval.images = images_; eval.audio = audio_; eval.diagnostics = &diagnostics;
    auto sampler = prepare_field_stack_sampler(eval, sampled_, {}, std::vector<FieldAssignment>(layers.begin(), layers.end()));
    if (auto warning = diagnostics.warning(); !warning.empty()) { error = std::move(warning); return {}; }
    if (!sampler) return fail("Sample Field source cannot be prepared; check its transform and references.");
    at = samplers_.emplace(key, std::move(sampler)).first;
  }
  // Arbitrary point samples carry the graph owner's identity, not fabricated
  // curve/vertex provenance. Member selections use the explicit ordinal input.
  SelectionSample selection; selection.owner = &owner;
  selection.occurrence = static_cast<std::uint32_t>(values[2]);
  if (const auto* generate = sampled_.find_generate_modifier(owner)) selection.components = generate->cloner_components;
  const FieldSampleIndex member{static_cast<std::uint32_t>(values[2]), static_cast<std::uint32_t>(values[3])};
  return at->second({values[0], values[1]}, static_cast<std::uint32_t>(values[4]), selection, member);
}
} // namespace vecto::core
