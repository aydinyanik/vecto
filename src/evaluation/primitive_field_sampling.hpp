#pragma once
// Field layers of primitives (primitive_field_targets.hpp). Values
// are written to the evaluation copy only; the authored intent stays unchanged.
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/primitive_paths.hpp"

#include <memory>
#include <optional>

namespace vecto::core {

class Document;

struct PrimitiveFieldSampling final {
  // Targets read per point (PrimitivePointFields); null when all are read whole.
  std::shared_ptr<const PrimitivePointFields> points;
  // A Field stack could not be prepared: the intent is left authored.
  std::optional<EvaluationWarning> warning;
};

// Applies the targets read for the whole object to `sampled` (the animation-sampled
// intent) at its origin. A layer's Points setting picks Whole Object or Per Point;
// Automatic follows primitive_field_default_per_point. `world` maps object space to
// the artboard, where Fields are placed.
[[nodiscard]] PrimitiveFieldSampling sample_primitive_fields(const EvalContext& eval,
    const Document& document, PrimitiveIntent& sampled, AffineTransform world);
// A graph Primitive node's wired Fields (RectangleEvaluator::set_graph_primitive_fields): its
// resolved layers, the document they sample from, where the graph's object is there, and the
// graph pass's frame inputs.
struct GraphPrimitiveFields final {
  Uuid primitive;
  std::shared_ptr<const Document> document;
  std::vector<FieldAssignment> layers;
  AffineTransform owner_world;
  EvalContext eval;
};
// sample_primitive_fields with `fields`' layers in place of `sampled`'s own; `node_matrix` maps
// the primitive into the graph's object.
[[nodiscard]] PrimitiveFieldSampling sample_graph_primitive_fields(const GraphPrimitiveFields& fields,
    PrimitiveIntent& sampled, AffineTransform node_matrix);
// Per point, Hypocycloid level `level` drawn as its own item, in object space.
[[nodiscard]] std::optional<PrimitivePointFields> hypocycloid_level_points(
    const PrimitiveFieldSampling& sampling, std::uint32_t level);

}  // namespace vecto::core
