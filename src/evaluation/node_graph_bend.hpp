#pragma once
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/work_pool.hpp"

namespace vecto::core {
struct EvalContext;
struct FieldStackSampler;

// The node's resolved Fields list, read in `document` (the graph's evaluated Fields placed in
// its object's document) whose world places the graph owner at `owner_world`.
struct GraphFieldPlacement final {
  const EvalContext* eval{};
  const Document* document{};
  const std::vector<FieldAssignment>* layers{};
  AffineTransform owner_world{};
};

// The Fields wired into a Bend, deformer Modifier or Generate node's Field sockets (MAT-012),
// bound to its deformation as a scene deformer binds its Fields list
// (node_graph_deformer_fields.cpp); a Generate node samples placement() itself
// (GraphGenerateFields).
class GraphDeformerFields {
 public:
  virtual ~GraphDeformerFields() = default;
  [[nodiscard]] virtual GraphFieldPlacement placement() const = 0;
  // Prepares the layers for `intent`'s cage over `input` (graph-owner-local geometry); false,
  // with `error` set, when they cannot be read there.
  [[nodiscard]] virtual bool prepare(const BendIntent& intent, const AffineTransform& cage_to_owner,
                                     const GraphGeometry& input, std::string& error) = 0;
  // Binds them to the deformation of member `index` of `count` (bind_deformer_fields).
  virtual void bind(BendEvaluationContext& context, std::uint32_t index, std::uint32_t count) const = 0;
  // The prepared sampler and the intent carrying the layers, for a deformer that reads its
  // Fields while it prepares (Slice Extend).
  [[nodiscard]] virtual const FieldStackSampler& sampler() const = 0;
  [[nodiscard]] virtual const BendIntent& intent() const = 0;
};

// `context` with `fields` bound for member `i` of `input`, numbered as a scene deformer
// numbers its items (field_sample_index); `native` alone without Fields.
inline const BendEvaluationContext& graph_deformer_member_context(const BendEvaluationContext& native,
    const GraphDeformerFields* fields, const GraphGeometry& input, std::size_t i, BendEvaluationContext& context) {
  if (!fields) return native;
  context = native;
  const auto& member = input.members[i];
  if (member.count > 1) fields->bind(context, member.index, member.count);
  else fields->bind(context, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(input.members.size()));
  return context;
}

// Deforms every member in the cage space `cage_to_owner` maps into the graph owner; `fields`,
// when set, is prepared for this cage.
inline std::optional<GraphValue> evaluate_graph_bend_in(const BendIntent& intent, const GraphGeometryPtr& input,
    const AffineTransform& cage_to_owner, const BendEvaluationContext& native, std::string& error,
    const GraphDeformerFields* fields = nullptr) {
  const auto owner_to_cage = inverse(cage_to_owner);
  if (!owner_to_cage) { error = "Bend cage transform cannot be inverted."; return {}; }
  auto output = std::make_shared<GraphGeometry>();
  output->members.resize(input->members.size());
  std::vector<std::string> errors(input->members.size());
  std::size_t work{};
  for (const auto& member : input->members) work += member.path->elements.size();
  parallel_work(input->members.size(), work, [&](std::size_t i) {
    const auto& member = input->members[i];
    if (member.path->elements.empty()) { output->members[i] = member; return; }
    BendEvaluationContext bound;
    const auto& context = graph_deformer_member_context(native, fields, *input, i, bound);
    const auto result = evaluate_bend_path(member.path, intent, {0, 0, intent.width, intent.height},
        context, compose(*owner_to_cage, member.local_matrix));
    // Never publish a partly deformed population or hide native source bypass.
    if (result.warning) { errors[i] = *result.warning; return; }
    if (!result.path) { errors[i] = "Bend produced no usable geometry."; return; }
    output->members[i] = {result.path, cage_to_owner, member.index, member.count, member.filled_region};
  }, WorkOrder::stable);
  // Preserve source-order diagnostics regardless of worker completion order.
  for (const auto& warning : errors) if (!warning.empty()) {
    error = warning; return {};
  }
  return GraphValue{GraphGeometryPtr{output}};
}
inline std::optional<GraphValue> evaluate_graph_bend(const BendIntent& intent,
    const GraphGeometryPtr& input, const GeometryEvaluationContext& context, std::string& error,
    GraphDeformerFields* fields = nullptr) {
  // Identity keeps canonical paths and lightweight population transforms intact; a deformer
  // with Fields still runs, as in the hierarchy.
  if (input->members.empty() || (!fields && deformer_is_identity(intent))) return GraphValue{input};
  const auto cage_to_owner = affine_from(intent.transform);
  const BendEvaluationContext native{context.quality, compose(context.local_to_view, cage_to_owner),
      compose(context.local_to_document, cage_to_owner)};
  if (fields && !fields->prepare(intent, cage_to_owner, *input, error)) return {};
  return evaluate_graph_bend_in(intent, input, cage_to_owner, native, error, fields);
}
}
