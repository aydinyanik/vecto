#include "node_graph_modifier_references.hpp"

#include "../modifiers/rig_binding_map.hpp"
#include "graph_attribute_transfer.hpp"
#include "image_trace_cache.hpp"
#include "image_trace_evaluator.hpp"
#include "node_graph_bend.hpp"
#include "node_graph_image_trace.hpp"
#include "node_graph_item_modifiers.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/node_graph_modifiers.hpp"

namespace vecto::core::graph_engine {
namespace {
std::optional<GraphValue> image_trace(GraphPass& pass, const PropertyGraphNode& node, const GraphNativeSource& configured,
    const Uuid& target, const AffineTransform& owner_world, double time_seconds,
    const GeometryEvaluationContext& context, std::string& error) {
  if (!pass.document.raster.find_image(target)) { error = "Image Trace needs an Image object."; return {}; }
  const auto owner_inverse = inverse(owner_world);
  if (!owner_inverse) { error = "Image Trace requires an invertible graph-owner transform."; return {}; }
  const auto* sources = pass.resources.items(target, error);
  if (!sources) return {};
  const auto& intent = *configured.document.find_generate_modifier(configured.owner);
  const auto key = "image_trace/" + node.id.text();
  auto cache = std::static_pointer_cast<ImageTraceEvaluationCache>(graph_items::take_cache(key));
  EvaluationMetrics metrics;
  std::optional<EvaluationWarning> warning;
  // Outputs land where the hierarchy would place them in the world: at the image.
  const auto traced = evaluate_image_trace(EvalContext{}, configured.document, intent, intent.id, owner_world, *sources,
      {}, time_seconds, {}, {}, context.quality, metrics, warning, cache);
  graph_items::return_cache(key, cache);
  if (traced.empty() && warning) { error = warning->detail; return {}; }
  auto output = std::make_shared<GraphGeometry>();
  output->members.reserve(traced.size());
  for (const auto& item : traced) {
    if (!item.path) continue;
    auto member = graph_items::member_of(item, item.member_index, item.member_count);
    member.local_matrix = compose(*owner_inverse, item.world_matrix);
    output->members.push_back(std::move(member));
  }
  return GraphValue{GraphGeometryPtr{std::move(output)}};
}

std::optional<GraphValue> rig_binding(GraphPass& pass, const Uuid& owner, const GraphNativeSource& configured,
    const Uuid& target, const AffineTransform& owner_world, const GraphGeometryPtr& input,
    const GeometryEvaluationContext& context, std::string& error) {
  const auto* binding = pass.document.find_bend(target);
  if (!binding || binding->kind != DeformerKind::rig_binding) { error = "Rig Binding needs a Rig Binding object."; return {}; }
  if (binding->rig_binding.method != RigBindingMethod::curve_follow) {
    error = "Graph Rig Binding follows Curve Follow bindings; Weighted and Mesh weights belong to document artwork.";
    return {};
  }
  // Settings are the node's; the bound rest pose (method, route, weights, cage) is the binding's.
  auto intent = *configured.document.find_bend(configured.owner);
  intent.rig_binding.method = binding->rig_binding.method;
  intent.rig_binding.route = binding->rig_binding.route;
  intent.rig_binding.weights = binding->rig_binding.weights;
  intent.rig_binding.cage = binding->rig_binding.cage;
  intent.width = binding->width; intent.height = binding->height;
  if (input->members.empty() || deformer_is_identity(intent)) return GraphValue{input};
  const auto binding_world = pass.document.world_matrix(target);
  const auto binding_inverse = binding_world ? inverse(*binding_world) : std::nullopt;
  const auto owner_inverse = inverse(owner_world);
  if (!binding_inverse || !owner_inverse) { error = "Rig Binding requires invertible binding and graph-owner transforms."; return {}; }
  const auto cage_to_owner = compose(*owner_inverse, *binding_world);
  BendEvaluationContext native{context.quality, compose(context.local_to_view, cage_to_owner),
      compose(context.local_to_document, cage_to_owner)};
  std::string problem;
  native.rig_binding_plan = prepare_document_rig_binding(pass.document, intent.rig_binding, owner, *binding_inverse, problem);
  if (!native.rig_binding_plan) { error = problem.empty() ? "Rig Binding cannot pose its bones." : problem; return {}; }
  auto result = evaluate_graph_bend_in(intent, input, cage_to_owner, native, error);
  const auto* output = result ? std::get_if<GraphGeometryPtr>(&*result) : nullptr;
  if (!output || (*output)->members.size() != input->members.size()) return result;
  // Deformation moves points in place; each member keeps its attributes.
  auto deformed = std::make_shared<GraphGeometry>(**output);
  for (std::size_t i = 0; i < input->members.size(); ++i)
    transfer_graph_attributes(input->members[i], deformed->members[i], true);
  return GraphValue{GraphGeometryPtr{std::move(deformed)}};
}
}  // namespace

std::optional<GraphValue> evaluate_graph_modifier_reference(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context) {
  const auto& node = *ctx.node;
  const auto* reference = graph_modifier_reference(node);
  const auto geometry_count = graph_geometry_input_count(node);
  if (!reference || inputs.size() != graph_input_count(node) || inputs.size() < geometry_count) {
    error = "Modifier settings are invalid."; return {};
  }
  const auto& owner = ctx.graph().owner;
  // An image wired into Image Trace's Image input is traced in place of the referenced Image.
  const bool graph_image = graph_modifier_image_input(node, 0) && graph_input(node, 0);
  std::optional<Uuid> target;
  if (!graph_image) {
    if (node.reference.target.empty() && node.reference.path.empty()) {
      error = "Pick the " + std::string(reference->label) + " object for this node."; return {};
    }
    target = resolve_graph_reference(pass.document, owner, node.reference, &error);
    if (!target) return {};
  }
  std::vector<AnimationValue> values;
  for (std::size_t port = geometry_count; port < inputs.size(); ++port) std::visit([&](const auto& value) {
    if constexpr (std::is_constructible_v<AnimationValue, decltype(value)>) values.emplace_back(value);
  }, inputs[port]);
  const auto configured = configured_graph_modifier(node, values);
  if (!configured) { error = "Modifier settings have an incompatible type or value."; return {}; }
  const auto owner_world = (pass.geometry_document ? *pass.geometry_document : pass.document).world_matrix(owner)
      .value_or(AffineTransform{});
  if (graph_image)
    return evaluate_graph_image_trace(pass, ctx, *configured->document.find_generate_modifier(configured->owner),
                                      owner_world, error);
  if (reference->role == GraphModifierReferenceRole::image)
    return image_trace(pass, node, *configured, *target, owner_world, time_seconds, context, error);
  const auto* input = std::get_if<GraphGeometryPtr>(&inputs.front());
  if (!input || !*input) { error = "Connect Geometry to the Geometry input."; return {}; }
  for (const auto& member : (*input)->members)
    if (!member.path) { error = "Input geometry has an invalid path or transform."; return {}; }
  return rig_binding(pass, owner, *configured, *target, owner_world, *input, context, error);
}
}  // namespace vecto::core::graph_engine
