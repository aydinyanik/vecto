#include "node_graph_deformer_fields.hpp"

#include "deformer_field_evaluation.hpp"
#include "effector_field_evaluator.hpp"
#include "graph_field_layers.hpp"
#include "node_graph_bend.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/node_graph_native.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <memory>
#include <optional>
#include <utility>

namespace vecto::core::graph_engine {
namespace {

// The node's resolved Fields list, read in the cage space of the deformation it drives.
class DeformerFields final : public GraphDeformerFields {
 public:
  EvalContext eval;
  std::vector<FieldAssignment> layers;
  std::shared_ptr<const Document> document;
  AffineTransform owner_world{};

  bool prepare(const BendIntent& intent, const AffineTransform& cage_to_owner, const GraphGeometry& input,
               std::string& error) override {
    intent_ = intent;
    intent_.field_assignments = layers;
    // Fields sample in their document's world; the deformation passes cage-space points.
    const auto cage_to_world = compose(owner_world, cage_to_owner);
    const auto world_to_cage = inverse(cage_to_world);
    const auto owner_to_cage = inverse(cage_to_owner);
    if (!world_to_cage || !owner_to_cage) {
      error = "Deformer cage transform cannot be inverted.";
      return false;
    }
    sampler_ = prepare_field_stack_sampler(eval, *document, *world_to_cage, intent_.field_assignments);
    if (!sampler_) {
      error = "Modifier Field stack could not be prepared; input is passed through.";
      return false;
    }
    // Whole Object layers read once at the centre of the whole input (deformer_input_center).
    std::optional<Rect> box;
    for (const auto& member : input.members) {
      if (!member.path) continue;
      const auto bounds = transformed_bounds(member.path->bounds, compose(*owner_to_cage, member.local_matrix));
      box = box ? united(*box, bounds) : bounds;
    }
    whole_object_ = box ? Point{box->x + box->width * 0.5, box->y + box->height * 0.5} : Point{};
    return true;
  }

  void bind(BendEvaluationContext& context, std::uint32_t index, std::uint32_t count) const override {
    bind_deformer_fields(context, intent_, sampler_, FieldSampleIndex{index, count}, {}, whole_object_);
  }

  GraphFieldPlacement placement() const override { return {&eval, document.get(), &layers, owner_world}; }

  const FieldStackSampler& sampler() const override { return sampler_; }
  const BendIntent& intent() const override { return intent_; }

 private:
  BendIntent intent_;
  FieldStackSampler sampler_;
  Point whole_object_{};
};

}  // namespace

std::optional<GraphValue> evaluate_graph_deformer_fields(GraphPass& pass, const Context& ctx,
    const std::vector<GraphValue>& inputs, std::string& error, double time_seconds,
    const GeometryEvaluationContext& context) {
  const auto fail = [&](std::string message) -> std::optional<GraphValue> {
    error = std::move(message);
    return {};
  };
  const auto& node = *ctx.node;
  // Each Field socket carries the Field the graph evaluated for it.
  std::vector<GraphFieldSocketValue> wired;
  for (std::size_t port = 0; port < inputs.size(); ++port) {
    const auto property = graph_fx_field_socket(node, port);
    if (property.empty()) continue;
    const auto* field = std::get_if<GraphFieldPtr>(&inputs[port]);
    if (!field) return fail("A Field socket takes a Field.");
    if (*field) wired.emplace_back(std::string(property), *field);
  }
  EvalDiagnostics diagnostics;
  DeformerFields fields;
  fields.layers = node.field_layers.get();
  fields.eval.authored = pass.authored ? pass.authored : &pass.document;
  fields.eval.frame = pass.frame;
  fields.eval.images = pass.images;
  fields.eval.audio = pass.audio;
  fields.eval.data_tables = pass.data_tables;
  fields.eval.diagnostics = &diagnostics;
  if (!resolve_graph_field_layers(fields.eval, wired, fields.layers, fields.document)) {
    if (auto warning = diagnostics.warning(); !warning.empty()) return fail(std::move(warning));
    // No layer reads a wired Field: the node's own deformation.
    return evaluate_graph_native(node, inputs, error, time_seconds, context);
  }
  fields.eval.sampled = fields.document.get();
  // The node's geometry is in its object's space; Fields are placed in that object's document.
  fields.owner_world = fields.document->world_matrix(ctx.graph().owner).value_or(AffineTransform{});
  auto result = evaluate_graph_native(node, inputs, error, time_seconds, context, &fields);
  if (auto warning = diagnostics.warning(); !warning.empty()) return fail(std::move(warning));
  return result;
}

}  // namespace vecto::core::graph_engine
