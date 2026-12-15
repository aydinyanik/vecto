#include "node_graph_cloner_effectors.hpp"

#include "effector_field_evaluator.hpp"
#include "node_graph_cloner.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/graph_effector.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::graph_engine {
std::optional<GraphValue> evaluate_graph_cloner_effectors(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GraphAutomataSnapshot& automata) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> { error = std::move(message); return {}; };
  const auto& node = *ctx.node;
  if (inputs.size() != graph_input_count(node) || graph_native_input_count(node) != 2)
    return fail("Native geometry settings are invalid.");
  const auto* geometry = std::get_if<GraphGeometryPtr>(&inputs[0]);
  const auto* effectors = std::get_if<GraphEffectorPtr>(&inputs[1]);
  if (!geometry || !*geometry || !effectors || !*effectors || !(*effectors)->document)
    return fail(node.kind == PropertyGraphNodeKind::automata ? "Automata needs geometry and an Effector List." :
        "Cloner needs geometry and an Effector List.");
  std::vector<AnimationValue> values;
  for (std::size_t port = 2; port < inputs.size(); ++port) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[port]);
  const auto configured = configured_graph_native_source(node, values);
  const auto* source_intent = configured ? configured->document.find_generate_modifier(configured->owner) : nullptr;
  if (!source_intent) return fail("Native geometry settings have an incompatible type or value.");
  const auto& source = **geometry;
  std::size_t count{};
  if (!graph_cloner_within_budget(*source_intent, source, count)) return fail("Cloner exceeds the native member budget.");
  if (source.members.empty() || !count) return GraphValue{GraphGeometryPtr{std::make_shared<GraphGeometry>()}};
  auto placements = evaluate_cloner_placements(configured->document, *source_intent, {});
  if (placements.warning) return fail(*placements.warning);
  // The hierarchy Cloner's own Value, Opacity and Color tint the placements before Effectors.
  if (placements.attributes.empty()) placements.attributes.resize(placements.transforms.size());
  for (auto& point : placements.attributes) {
    point.value *= source_intent->cloner_value; point.opacity *= source_intent->cloner_opacity;
    point.color = modulate_color(point.color, source_intent->cloner_color);
  }
  // All source members form one source, as one graph input is one Cloner child.
  std::optional<Rect> bounds;
  for (const auto& member : source.members)
    if (member.path) {
      const auto box = transformed_bounds(member.path->bounds, member.local_matrix);
      bounds = bounds ? united(*bounds, box) : box;
    }
  auto anchor = [box = bounds.value_or(Rect{})](std::uint32_t, std::uint32_t, GeneratedMemberAnchor at) {
    return resolve_generated_member_anchor(box, std::nullopt, at);
  };
  const auto& list = **effectors;
  auto intent = *source_intent;
  intent.id = ctx.graph().owner;
  intent.cloner_effectors = list.effectors;
  std::shared_ptr<const AutomataSnapshot> snapshot;
  if (automata && !(snapshot = automata(intent, placements, *list.document, error))) return {};
  EvalDiagnostics diagnostics;
  EvalContext eval;
  eval.authored = pass.authored ? pass.authored : &pass.document; eval.sampled = list.document.get();
  eval.frame = pass.frame; eval.images = pass.images; eval.audio = pass.audio; eval.data_tables = pass.data_tables; eval.diagnostics = &diagnostics;
  const auto owner = list.document->world_matrix(ctx.graph().owner).value_or(AffineTransform{});
  const auto owner_inverse = inverse(owner).value_or(AffineTransform{});
  const auto effected = evaluate_cloner_effectors(eval, *list.document, intent, owner_inverse, placements.transforms,
      placements.random_indices, 1, std::move(anchor), placements.attributes, {}, time_seconds, pass.audio,
      placements.layout, std::move(snapshot));
  if (auto warning = diagnostics.warning(); !warning.empty()) return fail(std::move(warning));
  if (!effected.complete) return fail(effected.warning.value_or("Effector List cannot be evaluated."));
  std::vector<AffineTransform> transforms;
  std::vector<std::uint32_t> copies;
  transforms.reserve(effected.occurrences.size()); copies.reserve(effected.occurrences.size());
  for (const auto& occurrence : effected.occurrences) {
    transforms.push_back(occurrence.transform);
    copies.push_back(occurrence.occurrence_index);
  }
  return graph_cloner_members(source, transforms, copies, static_cast<std::uint32_t>(placements.transforms.size()),
      node.id, error);
}
}  // namespace vecto::core::graph_engine
